/**
 * @file event-looper.cc
 * @brief Selects the native dispatcher and implements ownership of the event pump.
 */

#include "event-looper.h"
#include "backend/event-looper-backend.h"
#include "task-queue-state.h"
#include "../diagnostics/check.h"
#include "../functional/scope-exit.h"
#include "../timer/timer.h"

#include <algorithm>
#include <chrono>
#include <utility>

namespace XOS::Common {
namespace {

/**
 * @brief Native dispatcher registered for the calling thread.
 */
constinit thread_local EventLooper* currentLooper = nullptr;

/**
 * @brief Build the error for a mode or operation unavailable on this platform.
 * @return A portable unsupported-operation code.
 */
std::error_code Unsupported() noexcept {
    return std::make_error_code(std::errc::operation_not_supported);
}

}  // namespace

/**
 * @brief Native task adapter and resources used to stop an owned dispatcher.
 */
struct EventLooper::Impl {
    /**
     * @brief Give a platform adapter the current thread's timer queue.
     * @param mode How the caller will drive dispatch.
     * @param backend Fully initialized adapter on the current thread.
     */
    Impl(Mode mode, std::unique_ptr<Detail::EventLooperBackend>&& backend)
        : backend_(std::move(backend)), runner_(backend_->GetTaskRunner()), mode_(mode) {
        const auto queue              = runner_.queue_.lock();
        queue->native_timer_context_  = this;
        queue->native_timer_dispatch_ = [](void* context) {
            auto& timer = static_cast<Impl*>(context)->timer_;
            // One timer callback consumes one turn of the native dispatch batch.
            timer.Tick(1);
        };
        timer_.BindWake(
            this,
            [](void* context, std::uint64_t delay) noexcept {
                static_cast<Impl*>(context)->ArmTimer(delay);
            },
            [](void* context) noexcept {
                return static_cast<const Impl*>(context)->AcceptsTimers();
            });
    }

    /**
     * @brief Check the shared queue for a shutdown request before accepting timer work.
     * @return True while the queue remains open.
     */
    [[nodiscard]] bool AcceptsTimers() const noexcept {
        const auto            queue = runner_.queue_.lock();
        const std::lock_guard lock(queue->mutex_);
        return !queue->closed_after_;
    }

    /**
     * @brief Arm or clear the timer source and interrupt the platform's wait.
     * @param delay Milliseconds until the next timer, or Timer::NO_WAKEUP.
     */
    void ArmTimer(std::uint64_t delay) noexcept {
        const auto            queue = runner_.queue_.lock();
        const std::lock_guard lock(queue->mutex_);
        if (queue->closed_after_) {
            return;
        }
        if (delay == Timer::NO_WAKEUP) {
            if (!queue->native_timer_due_) {
                return;
            }
            queue->native_timer_due_.reset();
            queue->native_timer_deferrals_ = 0;
        } else {
            using Milliseconds = std::chrono::milliseconds;
            constexpr auto kMaximumDelay =
                std::chrono::duration_cast<Milliseconds>(Deadline::Duration::max()).count();
            const Milliseconds bounded(std::min(delay, static_cast<std::uint64_t>(kMaximumDelay)));
            queue->native_timer_due_ = Deadline::After(bounded).GetTimePoint();
        }
        queue->WakeNativeLocked();
        queue->ready_.notify_one();
    }

    /**
     * @brief Stop dispatch before releasing the timer queue and native resources.
     */
    ~Impl() {
        Quit();
    }

    /**
     * @brief Close task and timer registration and wake an owned wait.
     */
    void Quit() {
        backend_->Quit();
        timer_.Close();
    }

    /**
     * @brief Selected event dispatcher.
     */
    const std::unique_ptr<Detail::EventLooperBackend> backend_;
    /**
     * @brief The backend's borrowed submission queue.
     */
    const SequencedTaskRunner runner_;
    /**
     * @brief Thread-local timeout and interval queue.
     */
    Timer timer_;
    /**
     * @brief Whether a host is responsible for dispatch.
     */
    const Mode mode_;
    /**
     * @brief Owner-thread guard against recursive Run().
     */
    bool running_ = false;
};

/**
 * @brief Consult the backends available in this build.
 * @param mode Requested dispatch ownership.
 * @return True when a native dispatcher exists for the requested mode.
 */
bool EventLooper::Supports(Mode mode) noexcept {
    return mode == Mode::TASKS || Detail::SupportsNativeEventLooper(mode);
}

/**
 * @brief Validate configuration and construct native resources on the current thread.
 * @param mode Requested dispatch ownership.
 * @param taskCapacity Number of pending tasks and timers the loop can hold.
 * @return A live native adapter or the creation error.
 */
EventLooper::CreateResult EventLooper::Create(Mode mode, std::size_t taskCapacity) {
    if ((mode != Mode::OWNED && mode != Mode::HOST && mode != Mode::TASKS) || taskCapacity == 0) {
        return CreateResult::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (!Supports(mode)) {
        return CreateResult::Failure(Unsupported());
    }
    if (currentLooper) {
        return CreateResult::Failure(std::make_error_code(std::errc::device_or_resource_busy));
    }
    try {
        return Adopt(
            mode,
            mode == Mode::TASKS ? Detail::CreateTaskEventLooper(taskCapacity)
                                : Detail::CreateNativeEventLooper(mode, taskCapacity));
    } catch (const std::system_error& error) {
        return CreateResult::Failure(error.code());
    }
}

/**
 * @brief Bind an initialized native adapter and publish the thread-local handles.
 * @param mode Dispatch ownership for the adapter.
 * @param backend Adapter that will own the task queue.
 * @return Owned looper or an unsupported-operation error.
 */
EventLooper::CreateResult EventLooper::Adopt(
    Mode                                          mode,
    std::unique_ptr<Detail::EventLooperBackend>&& backend) {
    if (!backend) {
        return CreateResult::Failure(Unsupported());
    }
    return CreateResult::Success(std::unique_ptr<EventLooper>(
        new EventLooper(std::make_unique<Impl>(mode, std::move(backend)))));
}

/**
 * @brief Install a fully initialized native adapter.
 * @param impl Backend owned by this looper.
 */
EventLooper::EventLooper(std::unique_ptr<Impl> impl) noexcept : impl_(std::move(impl)) {
    currentLooper   = this;
    Timer::current_ = &impl_->timer_;
}

/**
 * @brief Release the adapter on its owner outside an active Run() call.
 */
EventLooper::~EventLooper() {
    CHECK(impl_->runner_.RunsTasksInCurrentSequence());
    CHECK(!impl_->running_);
    CHECK(currentLooper == this);
    Timer::current_ = nullptr;
    currentLooper   = nullptr;
}

/**
 * @brief Identify a looper that relies on an external native pump.
 * @return True for host integration mode.
 */
bool EventLooper::IsHost() const noexcept {
    return impl_->mode_ == Mode::HOST;
}

/**
 * @brief Return the calling thread's registered native dispatcher.
 * @return Borrowed looper or null when the thread has no registration.
 */
EventLooper* EventLooper::Current() noexcept {
    return currentLooper;
}

/**
 * @brief Read the current looper's task submission handle.
 * @return A handle that rejects posts if no looper is present or its queue has closed.
 */
SequencedTaskRunner EventLooper::CurrentTaskRunner() noexcept {
    return currentLooper ? currentLooper->GetTaskRunner() : SequencedTaskRunner{};
}

/**
 * @brief Borrow the native adapter's task queue.
 * @return Weak posting handle for other threads and asynchronous replies.
 */
SequencedTaskRunner EventLooper::GetTaskRunner() const noexcept {
    return impl_->runner_;
}

/**
 * @brief Read the wake descriptor of a descriptor-backed host.
 * @return Borrowed descriptor or -1 for other integration mechanisms.
 */
int EventLooper::GetHostDescriptor() const noexcept {
    return impl_->mode_ == Mode::HOST ? impl_->backend_->GetHostDescriptor() : -1;
}

/**
 * @brief Dispatch one Linux host batch without recursively dispatching queue callbacks.
 * @return True when a callback ran.
 */
bool EventLooper::DispatchHostEvents() {
    if (GetHostDescriptor() < 0 || !impl_->runner_.RunsTasksInCurrentSequence() ||
        impl_->running_) {
        return false;
    }
    impl_->running_ = true;
    const ScopeExit reset([this]() noexcept { impl_->running_ = false; });
    return impl_->backend_->DispatchHostEvents();
}

/**
 * @brief Enter the owner-thread dispatcher, rejecting host and nested calls.
 * @return The exit code or a native pump error.
 */
EventLooper::RunResult EventLooper::Run() {
    if (impl_->mode_ == Mode::HOST) {
        return RunResult::Failure(Unsupported());
    }
    if (!impl_->runner_.RunsTasksInCurrentSequence()) {
        return RunResult::Failure(std::make_error_code(std::errc::operation_not_permitted));
    }
    if (impl_->running_) {
        return RunResult::Failure(std::make_error_code(std::errc::operation_in_progress));
    }
    impl_->running_ = true;
    const ScopeExit reset([this]() noexcept { impl_->running_ = false; });
    const auto      result = impl_->backend_->Run();
    impl_->timer_.Close();
    return result;
}

/**
 * @brief Stop Common task dispatch and wake an owned event pump.
 */
void EventLooper::Quit() {
    impl_->Quit();
}

/**
 * @brief Register a native POSIX watch and adapt its readiness flags.
 * @param descriptor Nonblocking descriptor to duplicate.
 * @param interest Conditions required for dispatch.
 * @param callback Handler invoked on the owner thread.
 * @param once Whether the watch expires when an event is claimed.
 * @return Watch ID or the registration error.
 */
Result<EventLooper::WatchId, std::error_code> EventLooper::WatchDescriptor(
    int                descriptor,
    DescriptorInterest interest,
    WatchCallback&&    callback,
    bool               once) {
    return impl_->backend_->WatchDescriptor(descriptor, interest, std::move(callback), once);
}

/**
 * @brief Remove a POSIX watch by its generation ID.
 * @param id Previously registered watch ID.
 * @return Success or the reason the watch could not be removed.
 */
Result<void, std::error_code> EventLooper::UnwatchDescriptor(WatchId id) {
    return impl_->backend_->UnwatchDescriptor(id);
}

}  // namespace XOS::Common
