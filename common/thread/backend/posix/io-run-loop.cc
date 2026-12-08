/**
 * @file io-run-loop.cc
 * @brief Dispatches tasks alongside native descriptor readiness.
 */

#include "io-run-loop.h"
#include "io-poller.h"
#include "../../sequence-token.h"
#include "../../../diagnostics/check.h"
#include "../../../functional/scope-exit.h"

#include <atomic>
#include <cerrno>
#include <chrono>
#include <limits>
#include <map>
#include <stdexcept>
#include <utility>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

namespace XOS::Common {
namespace {

/**
 * @brief Owns one registered duplicate and keeps the callback alive during dispatch.
 */
class DescriptorWatch final {
public:

    /**
     * @brief Close the duplicate after removal and completion of any active dispatch.
     */
    ~DescriptorWatch() {
        if (descriptor_ >= 0) {
            // Retrying close after EINTR can close a reused descriptor on Linux.
            close(descriptor_);
        }
    }

    /**
     * @brief Owned close-on-exec descriptor.
     */
    int descriptor_ = -1;
    /**
     * @brief Registered poll interest flags.
     */
    short mask_ = 0;
    /**
     * @brief True for a fallback registration.
     */
    bool uses_poll_ = false;
    /**
     * @brief True when claiming the event also removes the watch.
     */
    bool one_shot_ = false;
    /**
     * @brief Callback invoked on the owner.
     */
    PosixIoRunLoop::WatchCallback callback_;
};

/**
 * @brief Map the public interest values to native poll bits.
 * @param interest Requested descriptor conditions.
 * @return Bit mask, or zero for invalid enum values.
 */
short InterestMask(PosixIoRunLoop::Interest interest) noexcept {
    switch (interest) {
    case PosixIoRunLoop::Interest::READ:       return POLLIN;
    case PosixIoRunLoop::Interest::WRITE:      return POLLOUT;
    case PosixIoRunLoop::Interest::READ_WRITE: return POLLIN | POLLOUT;
    }
    return 0;
}

/**
 * @brief Validate a watch limit before opening native event sources.
 * @param capacity Maximum number of watched descriptors.
 * @return Validated capacity.
 * @throws std::invalid_argument If the capacity is zero or cannot be used by poll fallback.
 */
std::size_t ValidateWatchCapacity(std::size_t capacity) {
    if (capacity == 0 || capacity >= std::numeric_limits<nfds_t>::max()) {
        throw std::invalid_argument("PosixIoRunLoop watch capacity is out of range");
    }
    return capacity;
}

/**
 * @brief Translate the next queue deadline to an integer poll timeout.
 * @param queue Task queue providing the earliest scheduled time.
 * @return Milliseconds rounded up and capped to the poll range, or -1 for an indefinite wait.
 */
int PollTimeout(const TaskQueue& queue) noexcept {
    const auto due = queue.NextDeadline();
    if (!due) {
        return -1;
    }
    using std::chrono::milliseconds;
    constexpr auto kMaximumTimeout = std::numeric_limits<int>::max();
    const auto     remaining       = Deadline(*due).Remaining();
    if (remaining >= milliseconds(kMaximumTimeout)) {
        return kMaximumTimeout;
    }
    return static_cast<int>(std::chrono::ceil<milliseconds>(remaining).count());
}

}  // namespace

/**
 * @brief Holds the task queue, native readiness and owner-thread registrations.
 */
struct PosixIoRunLoop::Impl {
    /**
     * @brief Acquire the platform event source and initialize bounded scheduling.
     * @param taskCapacity Maximum number of pending tasks.
     * @param watchCapacity Maximum number of descriptor watches.
     * @throws std::invalid_argument If either capacity is invalid.
     * @throws std::bad_alloc If storage cannot be allocated.
     * @throws std::system_error If the event source cannot be opened.
     */
    Impl(std::size_t taskCapacity, std::size_t watchCapacity)
        : watch_capacity_(ValidateWatchCapacity(watchCapacity)), queue_(taskCapacity) {
    }

    /**
     * @brief Dispatch ready work within a callback and elapsed-time budget.
     * @return True if a task or timer ran before yielding to I/O or the host.
     * @throws Any exception raised by a task.
     */
    bool DispatchTasks() {
        constexpr std::size_t kBatchSize   = 32;
        constexpr auto        kBatchBudget = std::chrono::milliseconds(4);
        const auto            budget       = Deadline::After(kBatchBudget);
        std::size_t           count        = 0;
        while (count < kBatchSize && !quit_.load()) {
            if (!queue_.TryDispatchNativeTimer()) {
                auto task = queue_.TryTake();
                if (!task) {
                    break;
                }
                std::move(task).Run();
            }
            ++count;
            // A slow callback may already have spent the budget by itself.
            if (budget.IsExpired()) {
                break;
            }
        }
        return count != 0;
    }

    /**
     * @brief Dispatch ready watches that still match the collected registration IDs.
     * @param timeoutMs Wait timeout or -1 for an indefinite wait.
     * @throws std::system_error If the native wait fails.
     * @throws Any exception raised by a watch.
     */
    void WaitAndDispatch(int timeoutMs) {
        for (const auto& ready : poller_.Wait(timeoutMs)) {
            if (quit_.load()) {
                break;
            }
            // An earlier callback may have removed or replaced this ID.
            const auto found = watches_.find(ready.id_);
            if (found == watches_.end()) {
                continue;
            }
            const auto active = found->second;
            if (active->one_shot_) {
                RemoveWatch(ready.id_);
            }
            active->callback_(
                active->descriptor_,
                Events{
                    .readable_ = (ready.mask_ & POLLIN) != 0,
                    .writable_ = (ready.mask_ & POLLOUT) != 0,
                    .hangup_   = (ready.mask_ & POLLHUP) != 0,
                    .error_    = (ready.mask_ & (POLLERR | POLLNVAL)) != 0,
                });
        }
    }

    /**
     * @brief Remove kernel interest before permitting callback captures to be destroyed.
     * @param id Watch to remove.
     * @return True if the watch was registered.
     */
    bool RemoveWatch(WatchId id) noexcept {
        auto removed = watches_.extract(id);
        if (removed.empty()) {
            return false;
        }
        const auto& watch = *removed.mapped();
        poller_.Remove(watch.descriptor_, watch.mask_, watch.uses_poll_);
        return true;
    }

    /**
     * @brief Release all registrations after shutdown has rejected further watches.
     */
    void ReleaseWatches() noexcept {
        while (!watches_.empty()) {
            // A capture destructor may safely remove another registration.
            RemoveWatch(watches_.begin()->first);
        }
    }

    // The task queue and kernel wake source live until all producers have stopped.

    /**
     * @brief Maximum number of concurrently registered descriptors.
     */
    const std::size_t watch_capacity_;

    /**
     * @brief Task queue used for wakeups, deadlines, and cross-thread submissions.
     */
    TaskQueue queue_;

    /**
     * @brief Native readiness backend and its wakeup resources.
     */
    Detail::IoPoller poller_;

    /**
     * @brief Shutdown request shared by the owner and posting threads.
     */
    std::atomic<bool> quit_{false};

    // Watch state belongs exclusively to the dispatch thread.

    /**
     * @brief Physical thread token captured when the loop is created.
     */
    const std::uint64_t owning_thread_ = Detail::CurrentThreadToken();

    /**
     * @brief Active registrations indexed by their opaque watch identifiers.
     */
    std::map<WatchId, std::shared_ptr<DescriptorWatch>> watches_;

    /**
     * @brief Most recently issued watch identifier.
     */
    WatchId last_id_ = 0;

    /**
     * @brief Whether the owner thread is currently running the loop.
     */
    bool running_ = false;
};

/**
 * @brief Create the queue and native descriptors for this thread.
 * @param taskCapacity Maximum number of pending tasks.
 * @param watchCapacity Maximum number of descriptor watches.
 */
PosixIoRunLoop::PosixIoRunLoop(std::size_t taskCapacity, std::size_t watchCapacity)
    : impl_(std::make_unique<Impl>(taskCapacity, watchCapacity)) {
    impl_->queue_.SetNativeWake(&impl_->poller_, [](void* context) noexcept {
        static_cast<Detail::IoPoller*>(context)->Wake();
    });
}

/**
 * @brief Shut down and release all watches before destroying the event source.
 */
PosixIoRunLoop::~PosixIoRunLoop() {
    CHECK(IsOnOwningThread());
    CHECK(!impl_->running_);
    Quit();
    impl_->queue_.SetNativeWake(nullptr, nullptr);
    impl_->ReleaseWatches();
}

/**
 * @brief Return the same scheduling destination used by direct I/O loop posts.
 * @return Weak posting handle with native wakeup and owner-thread affinity.
 */
SequencedTaskRunner PosixIoRunLoop::GetTaskRunner() const noexcept {
    return SequencedTaskRunner(impl_->queue_.state_, impl_->owning_thread_);
}

/**
 * @brief Add a watch after acquiring a close-on-exec duplicate.
 * @param descriptor Descriptor to duplicate.
 * @param interest Readiness to poll for.
 * @param callback Callback transferred when registration succeeds.
 * @return Unique watch ID or the reason for rejection.
 * @throws std::bad_alloc If allocating the registration fails.
 */
Result<PosixIoRunLoop::WatchId, std::error_code>
PosixIoRunLoop::Watch(int descriptor, Interest interest, WatchCallback&& callback) {
    return Watch(descriptor, interest, WatchMode::PERSISTENT, std::move(callback));
}

/**
 * @brief Commit map storage and native interest before taking ownership of the callback.
 * @param descriptor Descriptor to duplicate.
 * @param interest Readiness to request.
 * @param mode Watch lifetime.
 * @param callback Callback transferred when registration succeeds.
 * @return Watch ID or a system error.
 * @throws std::bad_alloc If watch storage cannot be allocated.
 */
Result<PosixIoRunLoop::WatchId, std::error_code>
PosixIoRunLoop::Watch(int descriptor, Interest interest, WatchMode mode, WatchCallback&& callback) {
    CHECK(IsOnOwningThread());
    using WatchResult = Result<WatchId, std::error_code>;
    if (impl_->quit_.load()) {
        return WatchResult::Failure(std::make_error_code(std::errc::operation_canceled));
    }
    const short mask = InterestMask(interest);
    if (!callback || mask == 0 || (mode != WatchMode::PERSISTENT && mode != WatchMode::ONCE)) {
        return WatchResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (impl_->watches_.size() == impl_->watch_capacity_ ||
        impl_->last_id_ == std::numeric_limits<WatchId>::max()) {
        return WatchResult::Failure(std::make_error_code(std::errc::no_buffer_space));
    }
    auto registration = std::make_shared<DescriptorWatch>();
    do {
        registration->descriptor_ = fcntl(descriptor, F_DUPFD_CLOEXEC, 0);
    } while (registration->descriptor_ == -1 && errno == EINTR);
    if (registration->descriptor_ == -1) {
        return WatchResult::Failure(std::error_code(errno, std::generic_category()));
    }
    const auto id       = impl_->last_id_ + 1;
    const auto position = impl_->watches_.emplace(id, registration).first;
    ScopeExit  rollback([&]() noexcept { impl_->watches_.erase(position); });
    const auto registered = impl_->poller_.Register(id, registration->descriptor_, mask);
    if (!registered) {
        return WatchResult::Failure(registered.GetError());
    }
    registration->uses_poll_ = registered.GetValue();
    registration->mask_      = mask;
    registration->one_shot_  = mode == WatchMode::ONCE;
    registration->callback_  = std::move(callback);
    impl_->last_id_          = id;
    rollback.Release();
    return WatchResult::Success(id);
}

/**
 * @brief Extract a registration before its callback can be destroyed.
 * @param id Registration to remove.
 * @return True when the ID was still registered.
 */
bool PosixIoRunLoop::Unwatch(WatchId id) {
    CHECK(IsOnOwningThread());
    return impl_->RemoveWatch(id);
}

/**
 * @brief Enqueue an immediately eligible task.
 * @param task Work transferred only on acceptance.
 * @return True if accepted.
 */
bool PosixIoRunLoop::TryPost(Task&& task) {
    return TryPostAt(std::move(task), Deadline::Clock::now());
}

/**
 * @brief Enqueue a delayed task and interrupt a native wait.
 * @param task Work transferred only on acceptance.
 * @param due Earliest execution time.
 * @return True if accepted.
 */
bool PosixIoRunLoop::TryPostAt(Task&& task, Deadline::TimePoint due) {
    return !impl_->quit_.load() && impl_->queue_.TryPostAt(std::move(task), due);
}

/**
 * @brief Enqueue an immediately eligible cancellable task.
 * @param task Work transferred only on acceptance.
 * @return Ticket for accepted work, or an empty value.
 */
TaskTicket PosixIoRunLoop::TryPostCancelable(Task&& task) {
    return TryPostCancelableAt(std::move(task), Deadline::Clock::now());
}

/**
 * @brief Enqueue a delayed cancellable task and interrupt a native wait.
 * @param task Work transferred only on acceptance.
 * @param due Earliest execution time.
 * @return Ticket for accepted work, or an empty value.
 */
TaskTicket PosixIoRunLoop::TryPostCancelableAt(Task&& task, Deadline::TimePoint due) {
    if (impl_->quit_.load()) {
        return {};
    }
    return impl_->queue_.TryPostCancelableAt(std::move(task), due);
}

/**
 * @brief Drive task and descriptor dispatch until shutdown.
 * @throws Any exception raised by polling or executing a callback.
 */
void PosixIoRunLoop::Run() {
    CHECK(IsOnOwningThread());
    CHECK(!impl_->running_);
    impl_->running_ = true;
    const ScopeExit reset([this]() noexcept {
        if (impl_->quit_.load()) {
            impl_->ReleaseWatches();
        }
        impl_->running_ = false;
    });
    while (!impl_->quit_.load()) {
        impl_->DispatchTasks();
        if (!impl_->quit_.load()) {
            impl_->WaitAndDispatch(PollTimeout(impl_->queue_));
        }
    }
}

/**
 * @brief Wake the owner before releasing captures that might wait on that thread.
 */
void PosixIoRunLoop::Quit() {
    impl_->quit_.store(true);
    impl_->queue_.CloseAndDiscard();
}

/**
 * @brief Borrow the Linux epoll descriptor for an outer GUI poller.
 * @return Descriptor owned by the inner poller.
 */
int PosixIoRunLoop::GetNativeDescriptor() const noexcept {
    return impl_->poller_.GetNativeDescriptor();
}

/**
 * @brief Read the next task or timer deadline for a hosted loop.
 * @return Earliest deadline snapshot or no pending work.
 */
std::optional<Deadline::TimePoint> PosixIoRunLoop::NextDeadline() const noexcept {
    return impl_->queue_.NextDeadline();
}

/**
 * @brief Consume native wakes before checking for tasks and elapsed timers.
 * @return True if any Common callback ran.
 */
bool PosixIoRunLoop::DispatchNativeBatch() {
    CHECK(IsOnOwningThread());
    CHECK(!impl_->running_);
    impl_->running_ = true;
    const ScopeExit reset([this]() noexcept { impl_->running_ = false; });
    impl_->WaitAndDispatch(0);
    return impl_->DispatchTasks();
}

/**
 * @brief Compare the current thread with the thread that created the loop.
 * @return True on the owner.
 */
bool PosixIoRunLoop::IsOnOwningThread() const noexcept {
    return Detail::CurrentThreadToken() == impl_->owning_thread_;
}

}  // namespace XOS::Common
