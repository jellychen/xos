/**
 * @file backend/reactor.cc
 * @brief Drives concurrent socket readiness and native completion events from one thread.
 */

#include "reactor.h"

#include "native-loop.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cerrno>
#include <functional>
#include <memory>
#include <mutex>
#include <system_error>
#include <thread>
#include <vector>

#if defined(_WIN32)
#include <windows.h>
#endif

namespace XOS::LinkProbe::Detail {
namespace {

using namespace std::chrono_literals;

/**
 * @brief Marks the event callback thread so a synchronous caller cannot block its own operation.
 */
thread_local bool onReactorThread = false;

/**
 * @brief Maximum in-flight probes before applying admission backpressure.
 */
constexpr std::size_t kActiveLimit = 32;

/**
 * @brief Maximum queue retirements or starts before servicing existing socket interests.
 */
constexpr std::size_t kAdmissionBatch = kActiveLimit;

/**
 * @brief Convert an absolute deadline to the bounded wait interval.
 * @param deadline Next scheduled deadline.
 * @return Remaining milliseconds or -1 when no deadline is scheduled.
 */
int PollTimeout(Clock::time_point deadline) noexcept {
    if (deadline == Clock::time_point::max()) {
        return -1;
    }
    return static_cast<int>(
        std::clamp(
            std::chrono::ceil<std::chrono::milliseconds>(deadline - Clock::now()),
            0ms,
            std::chrono::milliseconds(60000))
            .count());
}

/**
 * @brief Stores one request independently of the future and of storage in the reactor's queues.
 */
struct Operation {
    /**
     * @brief Destination or shared lookup, copied probe options and caller cancellation.
     */
    Address                         address_;
    std::shared_ptr<HostResolution> resolution_;
    Options                         options_;
    XOS::Common::StopToken          stop_;
    /**
     * @brief Terminal callback and absolute diagnostic deadline.
     */
    DiagnosticCompletion completion_;
    Clock::time_point    deadline_;
    /**
     * @brief Outstanding readiness, the suspended probe, and its cancellation registration.
     */
    IoWait                                                          wait_;
    std::optional<IoTask<Result>>                                   task_;
    std::optional<XOS::Common::StopCallback<std::function<void()>>> on_stop_;

    /**
     * @brief Check whether the destination is ready to acquire a native probe slot.
     * @return True for a numeric destination or a successfully resolved hostname.
     */
    [[nodiscard]] bool CanProbe() const noexcept {
        return !resolution_ || (resolution_->ready_.load(std::memory_order_acquire) &&
                                !resolution_->failure_ && resolution_->result_.IsSuccessful());
    }
};

/**
 * @brief Waits once per set of outstanding probes and advances the ready operations.
 */
class Reactor {
public:

    /**
     * @brief Create the native wake mechanism and start the single event loop.
     */
    Reactor() {
        pending_.reserve(kDiagnosticQueueLimit);
        active_.reserve(kActiveLimit);
        thread_ = std::thread([this] { Work(); });
    }

    /**
     * @brief Stop admission and drain native completions before closing the event queue.
     */
    ~Reactor() {
        Stop();
        thread_.join();
    }

    /**
     * @brief Close admission and wake the event loop to retire active operations.
     */
    void Stop() noexcept {
        stopping_.store(true);
        Wake();
    }

    /**
     * @brief Retain an operation until cancellation or completion.
     * @param op Owned operation.
     * @param immediate Whether to reserve an active slot.
     * @return Empty on admission, otherwise the reason it was rejected.
     */
    std::optional<Status> Submit(std::unique_ptr<Operation> op, bool immediate) {
        if (op->stop_.stop_possible()) {
            op->on_stop_.emplace(op->stop_, [this]() noexcept { Wake(); });
        }
        {
            const std::lock_guard lock(mutex_);
            if (stopping_.load()) {
                return Status::CANCELLED;
            }
            if (pending_.size() == kDiagnosticQueueLimit || (immediate && !HasProbeCapacity())) {
                return Status::BUSY;
            }
            pending_.push_back(std::move(op));
        }
        Wake();
        return {};
    }

    /**
     * @brief Wake the thread when work arrives or an operation is cancelled.
     */
    void Wake() noexcept {
        loop_.Wake();
    }

private:

    /**
     * @brief Check I/O admission capacity while holding the queue mutex.
     * @return True when active and runnable probes leave a spare slot.
     */
    [[nodiscard]] bool HasProbeCapacity() const noexcept {
        const auto now      = Clock::now();
        const auto runnable = std::count_if(pending_.begin(), pending_.end(), [&](const auto& op) {
            return op->deadline_ > now && !op->stop_.stop_requested() && op->CanProbe();
        });
        return active_count_ + static_cast<std::size_t>(runnable) < kActiveLimit;
    }

    /**
     * @brief Return the admission slot and publish a terminal result.
     * @param op Owned diagnostic that has finished or was cancelled.
     * @param result Result to use when the probe never started.
     * @param failure Resolver failure if it occurred before probing.
     */
    void
    Complete(std::unique_ptr<Operation> op, Result result = {}, std::exception_ptr failure = {}) {
        op->on_stop_.reset();
        if (op->resolution_) {
            op->resolution_->stop_.request_stop();
        }
        if (op->task_) {
            {
                const std::lock_guard lock(mutex_);
                --active_count_;
            }
            try {
                result = op->task_->await_resume();
            } catch (...) {
                failure = std::current_exception();
            }
        }
        op->completion_(std::move(result), std::move(failure));
    }

    /**
     * @brief Admit a bounded batch and retire timeouts, cancellations and failed lookups promptly.
     * @return True when another admission pass may have runnable work.
     */
    bool Admit() {
        for (std::size_t index = 0; index < kAdmissionBatch; ++index) {
            std::unique_ptr<Operation> op;
            Status                     terminal = Status::REACHED;
            bool                       resolved = false;
            {
                const auto            now = Clock::now();
                const std::lock_guard lock(mutex_);
                const auto            selected =
                    std::find_if(pending_.begin(), pending_.end(), [&](const auto& item) {
                        if (stopping_.load() || item->stop_.stop_requested() ||
                            item->deadline_ <= now) {
                            return true;
                        }
                        if (!item->resolution_) {
                            return active_count_ < kActiveLimit;
                        }
                        const auto& resolution = *item->resolution_;
                        return resolution.ready_.load(std::memory_order_acquire) &&
                               (resolution.failure_ || !resolution.result_.IsSuccessful() ||
                                active_count_ < kActiveLimit);
                    });
                if (selected == pending_.end()) {
                    return false;
                }
                op = std::move(*selected);
                pending_.erase(selected);
                if (stopping_.load() || op->stop_.stop_requested()) {
                    terminal = Status::CANCELLED;
                } else if (op->deadline_ <= now) {
                    terminal = Status::TIMEOUT;
                } else {
                    resolved = op->CanProbe();
                    if (resolved) {
                        ++active_count_;
                    }
                }
            }
            if (terminal != Status::REACHED) {
                Complete(std::move(op), Result{.status_ = terminal});
                continue;
            }
            if (!resolved) {
                auto result  = std::move(op->resolution_->result_);
                auto failure = std::move(op->resolution_->failure_);
                Complete(std::move(op), std::move(result), std::move(failure));
                continue;
            }

            try {
                const auto& address = op->resolution_ ? op->resolution_->address_ : op->address_;
#if defined(_WIN32)
                op->wait_.port_ = loop_.GetPort();
#endif
                op->task_.emplace(
                    ProbeResolved(address, op->options_, op->stop_, op->wait_, op->deadline_));
                op->task_->Start();
            } catch (...) {
                {
                    const std::lock_guard lock(mutex_);
                    --active_count_;
                }
                op->completion_(Result{.status_ = Status::SYSTEM_ERROR}, std::current_exception());
                continue;
            }
            if (op->task_->IsDone()) {
                Complete(std::move(op));
            } else {
                active_.push_back(std::move(op));
            }
        }
        return true;
    }

    /**
     * @brief Register new waits, collect native events and retire ready probes.
     * @param admitAgain True to collect events without blocking before another admission pass.
     */
    void Poll(bool admitAgain) {
        auto next = admitAgain ? Clock::now() : Clock::time_point::max();
        for (const auto& op : active_) {
            auto& io = op->wait_;
            if (!io.key_ && !io.arm_error_) {
                io.arm_error_ = loop_.Arm(io);
            }
            if (!io.cancel_sent_) {
                next = std::min(
                    next,
                    stopping_.load() || op->stop_.stop_requested() ? Clock::now() : io.deadline_);
            }
            if (io.arm_error_) {
#if defined(_WIN32)
                // If registering an already-submitted request fails, retain its buffer and
                // sample its native event until it completes. This path performs no network wait.
                next = std::min(next, io.pending_request_ ? Clock::now() + 5ms : Clock::now());
#else
                next = Clock::now();
#endif
            }
        }
        {
            const std::lock_guard lock(mutex_);
            for (const auto& op : pending_) {
                next = std::min(next, op->deadline_);
            }
        }

        std::array<NativeCompletion, kActiveLimit + 1> ready{};
        std::size_t                                    count = 0;
        const int waitError = loop_.Wait(ready, PollTimeout(next), count);
        if (waitError != 0) {
            // No new probes should start if the kernel wait facility has failed.
            stopping_.store(true);
        }

        // Walk backward so erasing a completed probe cannot invalidate the next index.
        for (std::size_t remaining = active_.size(); remaining != 0; --remaining) {
            const auto index = remaining - 1;
            auto&      op    = active_[index];
            auto&      io    = op->wait_;
            bool       signalled =
                std::any_of(ready.begin(), ready.begin() + count, [&](const auto& event) {
                    return event.overlapped_ ? event.overlapped_ == io.overlapped_
                                             : io.key_ != 0 && event.key_ == io.key_;
                });
            const bool cancelled = stopping_.load() || op->stop_.stop_requested();
            const bool timedOut  = Clock::now() >= io.deadline_;
#if defined(_WIN32)
            if (io.pending_request_ && (io.arm_error_ || waitError != 0)) {
                signalled = WaitForSingleObject(io.handle_, 0) == WAIT_OBJECT_0;
            }
            if (io.pending_request_ && !signalled) {
                if (!io.cancel_sent_ && (cancelled || timedOut || io.arm_error_)) {
                    CancelIoEx(io.pending_request_, static_cast<OVERLAPPED*>(io.overlapped_));
                    io.cancel_sent_ = true;
                }
                continue;
            }
#endif
            if (!signalled && !cancelled && !timedOut && !io.arm_error_ && !waitError) {
                continue;
            }
            // A resumed frame may close this descriptor and reuse its numeric value immediately.
            loop_.Disarm(io);
            if (cancelled) {
                io.Resume(WaitStatus::CANCELLED);
            } else if (timedOut) {
                io.Resume(WaitStatus::TIMEOUT);
            } else if (io.arm_error_ || waitError) {
                io.Resume(WaitStatus::POLL_FAILED, io.arm_error_ ? io.arm_error_ : waitError);
            } else {
                io.Resume(WaitStatus::READY);
            }
            if (op->task_->IsDone()) {
                auto completed = std::move(op);
                active_.erase(active_.begin() + static_cast<std::ptrdiff_t>(index));
                Complete(std::move(completed));
            }
        }
    }

    /**
     * @brief Advance the shared readiness loop until all native operations are retired.
     */
    void Work() {
        onReactorThread = true;
        while (true) {
            const bool admitAgain = Admit();
            if (stopping_.load() && active_.empty() && !admitAgain) {
                return;
            }
            Poll(admitAgain);
        }
    }

    /**
     * @brief Synchronizes incoming requests and the count of claimed active slots.
     */
    std::mutex                              mutex_;
    std::vector<std::unique_ptr<Operation>> pending_;
    /**
     * @brief Native operations owned exclusively by the event loop.
     */
    std::vector<std::unique_ptr<Operation>> active_;
    std::size_t                             active_count_ = 0;
    /**
     * @brief Shutdown flag published by the owner before waking the loop.
     */
    std::atomic<bool> stopping_ = false;
    /**
     * @brief Kernel event queue kept alive until the reactor thread has stopped.
     */
    NativeLoop loop_;
    /**
     * @brief Single thread that waits for readiness and resumes probes.
     */
    std::thread thread_;
};

/**
 * @brief Get the singleton while preserving native runtime shutdown order.
 * @return Shared readiness loop.
 */
Reactor& SharedReactor() {
    static Reactor reactor;
    return reactor;
}

/**
 * @brief Report a missing kernel event facility as an admission failure.
 * @param operation Owned numeric or hostname request.
 * @param immediate Require a free slot on submission.
 * @return Empty on success, otherwise the rejection status.
 * @throws std::system_error If startup fails for another reason, such as descriptor exhaustion.
 */
std::optional<Status> SubmitOperation(std::unique_ptr<Operation> operation, bool immediate) {
    Reactor* reactor;
    try {
        reactor = &SharedReactor();
    } catch (const std::system_error& error) {
        const auto status = SocketError(error.code().value()).status_;
        if (status == Status::UNSUPPORTED || status == Status::PERMISSION_DENIED) {
            return status;
        }
        throw;
    }
    return reactor->Submit(std::move(operation), immediate);
}

}  // namespace

/**
 * @brief Stop new probes before retiring the name service.
 */
void CloseReactorAdmission() noexcept {
    SharedReactor().Stop();
}

/**
 * @brief Schedule an owned resolved diagnostic.
 * @param address Resolved destination.
 * @param options Validated probe settings.
 * @param stop Cooperative cancellation.
 * @param completion Handler that receives the terminal outcome.
 * @param immediate Whether submission requires an active slot.
 * @param deadline Absolute diagnostic deadline.
 * @return Empty on admission, otherwise the rejection status.
 */
std::optional<Status> QueueProbe(
    const Address&         address,
    const Options&         options,
    XOS::Common::StopToken stop,
    DiagnosticCompletion   completion,
    bool                   immediate,
    Clock::time_point      deadline) {
    return SubmitOperation(
        std::unique_ptr<Operation>(new Operation{
            .address_    = address,
            .options_    = options,
            .stop_       = stop,
            .completion_ = std::move(completion),
            .deadline_   = deadline}),
        immediate);
}

/**
 * @brief Admit a diagnostic waiting for the name service to publish an address.
 * @param resolution Shared lookup state.
 * @param options Validated probe settings.
 * @param stop Caller cancellation.
 * @param completion Terminal callback.
 * @param immediate Whether spare I/O capacity is required at submission.
 * @param deadline Absolute diagnostic deadline.
 * @return Empty on admission or the rejection status.
 */
std::optional<Status> QueueHostProbe(
    const std::shared_ptr<HostResolution>& resolution,
    const Options&                         options,
    XOS::Common::StopToken                 stop,
    DiagnosticCompletion                   completion,
    bool                                   immediate,
    Clock::time_point                      deadline) {
    return SubmitOperation(
        std::unique_ptr<Operation>(new Operation{
            .resolution_ = resolution,
            .options_    = options,
            .stop_       = stop,
            .completion_ = std::move(completion),
            .deadline_   = deadline}),
        immediate);
}

/**
 * @brief Publish a lookup using release ordering before waking the readiness loop.
 * @param resolution Lookup state whose address is ready.
 * @param result Resolver outcome.
 * @param failure Exception raised by the resolver.
 */
void PublishHostResolution(
    HostResolution&    resolution,
    Result&&           result,
    std::exception_ptr failure) noexcept {
    // Cancellation and an admission failure can race while the resolver task is registered.
    if (resolution.published_.test_and_set(std::memory_order_relaxed)) {
        return;
    }
    resolution.result_  = std::move(result);
    resolution.failure_ = std::move(failure);
    resolution.ready_.store(true, std::memory_order_release);
    SharedReactor().Wake();
}

/**
 * @brief Report whether the current thread is delivering native completions.
 * @return True on the reactor thread.
 */
bool IsReactorThread() noexcept {
    return onReactorThread;
}

}  // namespace XOS::LinkProbe::Detail
