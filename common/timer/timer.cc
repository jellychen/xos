/**
 * @file timer.cc
 * @brief Coordinates timer registration, cancellation, and caller-driven dispatch.
 */

#include "timer.h"
#include "timer-heap.h"
#include "timer-wheel.h"
#include "../functional/scope-exit.h"
#include "../synchronization/runtime-mutex.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <limits>
#include <mutex>
#include <optional>
#include <utility>

namespace XOS::Common {
namespace {

/*
 * Some hosted C++ libraries omit steady_clock entirely. A supplied clock still works.
 */
#if defined(COMMON_TIMER_NO_STEADY_CLOCK) || defined(_LIBCPP_HAS_NO_MONOTONIC_CLOCK) || \
    (defined(_LIBCPP_HAS_MONOTONIC_CLOCK) && !_LIBCPP_HAS_MONOTONIC_CLOCK) ||           \
    (defined(__STDC_HOSTED__) && !__STDC_HOSTED__)
#define COMMON_TIMER_HAS_STEADY_CLOCK 0
#else
#define COMMON_TIMER_HAS_STEADY_CLOCK 1
#endif

/**
 * @brief Upper bound for both timestamps and queue identifiers.
 */
constexpr auto kMaxValue = std::numeric_limits<std::uint64_t>::max();

/**
 * @brief Allocate a fresh queue identity without reusing old values.
 * @return Queue identity, or zero after the identifier space is exhausted.
 */
std::uint64_t NextQueueId() noexcept {
    static std::atomic<std::uint64_t> last{0};
    auto                              previous = last.load(std::memory_order_relaxed);
    while (previous != kMaxValue) {
        if (last.compare_exchange_weak(previous, previous + 1, std::memory_order_relaxed)) {
            return previous + 1;
        }
    }
    return 0;
}

}  // namespace

namespace Detail {

/**
 * @brief Owns reusable timer slots, queues, clock, and serialized dispatch state.
 */
struct TimerState {
    /**
     * @brief Create a scheduler with the selected backend.
     * @param backend Active deadline queue.
     * @param clock Optional source of monotonic millisecond timestamps.
     * @throws std::bad_alloc If backend storage cannot be allocated.
     */
    TimerState(Timer::Backend backend, Timer::Clock clock)
        : clock_(clock),
          latest_time_(ReadTime()),
          heap_(storage_),
          wheel_(
              backend == Timer::Backend::WHEEL
                  ? std::make_unique<TimerWheel>(storage_, latest_time_.first)
                  : nullptr) {
    }

    /**
     * @brief Read one sample as a floor and ceiling in milliseconds.
     * @return Timestamp rounded down for eligibility and up for computing positive delays.
     */
    [[nodiscard]] std::pair<std::uint64_t, std::uint64_t> ReadTime() const noexcept {
        if (clock_) {
            const auto now = clock_();
            return {now, now};
        }

#if COMMON_TIMER_HAS_STEADY_CLOCK
        // Using a local origin keeps elapsed timestamps nonnegative.
        using SystemClock         = std::chrono::steady_clock;
        using Milliseconds        = std::chrono::milliseconds;
        static const auto kEpoch  = SystemClock::now();
        const auto        elapsed = SystemClock::now() - kEpoch;
        const auto        floor   = std::chrono::duration_cast<Milliseconds>(elapsed).count();
        const auto        ceiling = std::chrono::ceil<Milliseconds>(elapsed).count();
        return {static_cast<std::uint64_t>(floor), static_cast<std::uint64_t>(ceiling)};
#else
        return {};
#endif
    }

    /**
     * @brief Observe the clock without letting regressing samples move scheduling backward.
     * @return Monotonic floor and ceiling in milliseconds under the scheduler lock.
     */
    [[nodiscard]] std::pair<std::uint64_t, std::uint64_t> ObserveTime() noexcept {
        const auto [floor, ceiling] = ReadTime();
        latest_time_.first          = std::max(latest_time_.first, floor);
        latest_time_.second         = std::max(latest_time_.second, ceiling);
        return latest_time_;
    }

    /**
     * @brief Validate a registration while holding the scheduler lock.
     * @param handle Handle to validate.
     * @return True when its queue, slot, and generation all match an active registration.
     */
    [[nodiscard]] bool Contains(TimerHandle handle) const noexcept {
        if (handle.queue_ != id_ || !storage_.Contains(handle.index_)) {
            return false;
        }
        const auto& entry = storage_[handle.index_];
        return entry.location_ != TimerLocation::FREE && entry.generation_ == handle.generation_;
    }

    /**
     * @brief Move a detached slot into the selected deadline queue.
     * @param index Slot to enqueue.
     * @param deadline Absolute deadline in milliseconds.
     */
    void Enqueue(TimerIndex index, std::uint64_t deadline) noexcept {
        auto& entry     = storage_[index];
        entry.location_ = TimerLocation::QUEUED;
        ++last_order_;
        if (wheel_) {
            entry.deadline_ = deadline;
            entry.order_    = last_order_;
            wheel_->Add(index);
        } else {
            heap_.Add(index, deadline, last_order_);
        }
    }

    /**
     * @brief Recycle a detached slot and update the live count.
     * @param index Slot whose callback has been moved out.
     */
    void Release(TimerIndex index) noexcept {
        storage_.Release(index);
        --active_;
    }

    /**
     * @brief Register a callback after normalizing its delay and interval.
     * @param callback Callable moved into the slot on success.
     * @param delay Initial delay in milliseconds.
     * @param interval Repeat period in milliseconds, or zero for a one-shot timer.
     * @return Registration handle, or an empty handle when registration is unavailable.
     * @throws std::bad_alloc If new storage cannot be allocated.
     */
    [[nodiscard]] TimerHandle
    Schedule(TimerCallback&& callback, std::uint64_t delay, std::uint64_t interval) {
        const std::lock_guard lock(mutex_);
        if (!callback || closed_ || id_ == 0 || last_order_ == kMaxValue ||
            (accepting_ && !accepting_(wake_context_))) {
            return {};
        }

        const auto [floor, ceiling] = ObserveTime();
        const auto now              = delay == 0 ? floor : ceiling;
        if (delay > kMaxValue - now) {
            return {};
        }

        const auto index = storage_.Acquire();
        if (index == kNoTimer) {
            return {};
        }

        storage_.IntervalAt(index) = interval;
        storage_.CallbackAt(index) = std::move(callback);
        ++active_;
        Enqueue(index, now + delay);
        return TimerHandle(id_, index, storage_[index].generation_);
    }

    /**
     * @brief Unlink a registration before releasing its callback.
     * @param handle Registration to cancel.
     * @return True if canceled, including from inside its own interval callback.
     */
    bool Cancel(TimerHandle handle) noexcept {
        // Declare the callable before the lock so capture destruction can reenter the timer.
        TimerCallback         retired;
        const std::lock_guard lock(mutex_);
        if (closed_ || !Contains(handle)) {
            return false;
        }

        const auto index = handle.index_;
        auto&      entry = storage_[index];
        if (entry.location_ == TimerLocation::QUEUED) {
            if (wheel_) {
                wheel_->Remove(index);
            } else {
                heap_.Remove(index);
            }
        }

        retired = std::move(storage_.CallbackAt(index));
        Release(index);
        return true;
    }

    /**
     * @brief Run one claimed slot with the lock released around user code.
     * @param index Detached due timer slot.
     * @param repeatBase Rounded tick timestamp for the next interval deadline.
     * @param lock Current scheduler lock, reacquired before returning or throwing.
     * @throws Any exception raised by the callback.
     */
    void Invoke(TimerIndex index, std::uint64_t repeatBase, std::unique_lock<RuntimeMutex>& lock) {
        auto&      entry    = storage_[index];
        const auto interval = storage_.IntervalAt(index);
        const auto handle   = TimerHandle(id_, index, entry.generation_);
        auto       callback = std::move(storage_.CallbackAt(index));

        if (interval == 0) {
            Release(index);
        } else {
            entry.location_ = TimerLocation::RUNNING;
        }

        // No slot reference is used while callbacks can cancel it and immediately recycle it.
        lock.unlock();
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        std::exception_ptr failure;
        try {
            callback();
        } catch (...) {
            failure = std::current_exception();
        }
#else
        callback();
#endif
        if (interval == 0) {
            callback.Reset();
        }
        lock.lock();

        if (!closed_ && interval != 0 && Contains(handle)) {
            if (interval <= kMaxValue - repeatBase && last_order_ < kMaxValue) {
                storage_.CallbackAt(index) = std::move(callback);
                Enqueue(index, repeatBase + interval);
            } else {
                Release(index);
            }
        }

        // Destroy completed or canceled captures without holding the scheduler lock.
        if (callback) {
            lock.unlock();
            callback.Reset();
            lock.lock();
        }
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        if (failure) {
            std::rethrow_exception(failure);
        }
#endif
    }

    /**
     * @brief Read the pending deadline and the clock under one scheduler lock.
     * @return Milliseconds until the next callback, or Timer::NO_WAKEUP if none is queued.
     */
    [[nodiscard]] std::uint64_t NextDelay() noexcept {
        const std::lock_guard lock(mutex_);
        return NextDelayLocked();
    }

    /**
     * @brief Compute the next deadline while serializing updates to the native wake target.
     * @return Milliseconds until the next callback, or Timer::NO_WAKEUP if none is queued.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] std::uint64_t NextDelayLocked() noexcept {
        const auto now      = ObserveTime().first;
        const auto deadline = NextDeadlineLocked(now);
        return deadline ? (*deadline > now ? *deadline - now : 0) : Timer::NO_WAKEUP;
    }

    /**
     * @brief Read the absolute timestamp of the earliest queued timer.
     * @param now Monotonic timestamp for timing-wheel maintenance.
     * @return Earliest deadline or no queued timers.
     * @pre The caller holds mutex_.
     */
    [[nodiscard]] std::optional<std::uint64_t> NextDeadlineLocked(std::uint64_t now) noexcept {
        if (closed_ || active_ == 0) {
            return std::nullopt;
        }
        return wheel_ ? wheel_->NextWakeup(now) : heap_.NextDeadline();
    }

    /**
     * @brief Publish the earliest deadline when it changes.
     * @param force True when dispatch may already have claimed the previously published wake.
     */
    void PublishWake(bool force = false) noexcept {
        if (notify_) {
            // Publish under the timer lock so an older snapshot cannot overwrite a newer one.
            const std::lock_guard lock(mutex_);
            const auto            now      = ObserveTime().first;
            const auto            deadline = NextDeadlineLocked(now);
            if (force || deadline != published_deadline_) {
                published_deadline_ = deadline;
                const auto delay =
                    deadline ? (*deadline > now ? *deadline - now : 0) : Timer::NO_WAKEUP;
                notify_(wake_context_, delay);
            }
        }
    }

    /**
     * @brief Advance the selected queue within a bounded amount of work.
     * @param remaining Maximum dispatch and maintenance steps to perform.
     * @return Number of callbacks invoked.
     * @throws Any exception from a callback.
     */
    std::size_t Tick(std::size_t remaining) {
        std::unique_lock lock(mutex_);
        if (dispatching_ || closed_ || active_ == 0 || remaining == 0) {
            return 0;
        }

        const auto [floor, ceiling] = ObserveTime();
        const auto  cutoff          = last_order_;
        std::size_t invoked         = 0;

        dispatching_ = true;
        const ScopeExit resetDispatch([this]() noexcept { dispatching_ = false; });
        while (remaining > 0 && !closed_ && (!accepting_ || accepting_(wake_context_))) {
            const auto index =
                wheel_ ? wheel_->Take(floor, cutoff, remaining) : heap_.Take(floor, cutoff);
            if (index == kNoTimer) {
                break;
            }
            if (!wheel_) {
                --remaining;
            }
            ++invoked;
            Invoke(index, ceiling, lock);
        }
        return invoked;
    }

    /**
     * @brief Clock source, queue identity, and monotonic time bounds.
     */
    const Timer::Clock clock_;

    /**
     * @brief Process-local queue identity embedded in handles to prevent cross-queue cancellation.
     */
    const std::uint64_t id_ = NextQueueId();

    /**
     * @brief Nondecreasing floor and ceiling of observed timer time, in milliseconds.
     */
    std::pair<std::uint64_t, std::uint64_t> latest_time_;

    /**
     * @brief Scheduler lock, slot storage, and deadline backends.
     */
    RuntimeMutex mutex_;

    /**
     * @brief Owns timer slots and callbacks until dispatch, cancellation, or shutdown.
     */
    TimerStorage storage_;

    /**
     * @brief Deadline-ordered index used by the heap scheduling strategy.
     */
    TimerHeap heap_;

    /**
     * @brief Timing-wheel index allocated only for the wheel scheduling strategy.
     */
    std::unique_ptr<TimerWheel> wheel_;

    /**
     * @brief Live registration count, enqueue order, dispatch flag, and owner closure flag.
     */
    std::size_t active_ = 0;

    /**
     * @brief Most recently assigned insertion order for equal-deadline dispatch.
     */
    std::uint64_t last_order_ = 0;

    /**
     * @brief Prevents nested ticks from entering an active dispatch pass.
     */
    bool dispatching_ = false;

    /**
     * @brief Whether shutdown has permanently disabled timer creation and dispatch.
     */
    bool closed_ = false;

    /**
     * @brief Borrowed event loop installed before the timer becomes visible to callers.
     */
    void* wake_context_ = nullptr;

    /**
     * @brief Updates the owner's deadline while preserving timer-to-task queue lock order.
     */
    void (*notify_)(void*, std::uint64_t) noexcept = nullptr;

    /**
     * @brief Checks whether the owner can accept timer work without invoking user code.
     */
    bool (*accepting_)(void*) noexcept = nullptr;

    /**
     * @brief Last absolute deadline sent to the host.
     */
    std::optional<std::uint64_t> published_deadline_;
};

}  // namespace Detail

/**
 * @brief Report availability of default monotonic timing on the target runtime.
 * @return SUPPORTED when steady_clock is usable, or UNSUPPORTED otherwise.
 */
SystemSupport Timer::IsCurrentSystemSupported() noexcept {
#if COMMON_TIMER_HAS_STEADY_CLOCK
    return std::chrono::steady_clock::is_steady ? SystemSupport::SUPPORTED
                                                : SystemSupport::UNSUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

/**
 * @brief Create a queue with the requested backend and clock.
 * @param backend Data structure used to track deadlines.
 * @param clock Optional clock function returning milliseconds.
 * @throws std::bad_alloc If the scheduler cannot be allocated.
 */
Timer::Timer(Backend backend, Clock clock) {
    if (clock || IsCurrentSystemSupported() == SystemSupport::SUPPORTED) {
        state_ = std::make_shared<Detail::TimerState>(backend, clock);
    }
}

/**
 * @brief Stop dispatch and detach the scheduler before destroying callback captures.
 */
Timer::~Timer() {
    const auto state = std::move(state_);
    if (!state) {
        return;
    }
    const std::lock_guard lock(state->mutex_);
    state->closed_ = true;
}

/**
 * @brief Return the attached timer for the calling thread.
 * @return Borrowed timer or null if no EventLooper is registered.
 */
Timer* Timer::Current() noexcept {
    return current_;
}

/**
 * @brief Install a wake destination before the owner exposes the timer.
 * @param context Owner retaining the callback context.
 * @param notify Callback publishing the next relative deadline.
 * @param accepting Callback checking whether the owner can accept new timer work.
 */
void Timer::BindWake(
    void* context,
    void (*notify)(void*, std::uint64_t) noexcept,
    bool (*accepting)(void*) noexcept) noexcept {
    if (!state_) {
        return;
    }
    state_->wake_context_ = context;
    state_->notify_       = notify;
    state_->accepting_    = accepting;
}

/**
 * @brief Disable future registration and clear the armed native deadline.
 */
void Timer::Close() noexcept {
    const auto state = state_;
    if (!state) {
        return;
    }
    Detail::TimerStorage retired;
    {
        const std::lock_guard lock(state->mutex_);
        if (state->closed_) {
            return;
        }
        state->closed_ = true;
        state->active_ = 0;
        // A running callback already owns its callable locally and will not rearm after close.
        retired = std::exchange(state->storage_, Detail::TimerStorage{});
    }
    state->PublishWake();
}

/**
 * @brief Register a one-shot timer.
 * @param callback Callable moved into the timer.
 * @param delayMs Requested delay in milliseconds.
 * @return Registration handle or an empty handle if registration is unavailable.
 * @throws std::bad_alloc If callback or registration storage cannot be allocated.
 */
Timer::Handle Timer::SetTimeout(Callback&& callback, std::int64_t delayMs) {
    return SetTimeout<Callback>(std::move(callback), delayMs);
}

/**
 * @brief Register an interval with a positive millisecond period.
 * @param callback Callable moved into the timer.
 * @param intervalMs Requested repeat period in milliseconds.
 * @return Registration handle or an empty handle if registration is unavailable.
 * @throws Any exception raised while storing or registering the callable.
 */
Timer::Handle Timer::SetInterval(Callback&& callback, std::int64_t intervalMs) {
    return SetInterval<Callback>(std::move(callback), intervalMs);
}

/**
 * @brief Normalize the delay and schedule the prepared callback.
 * @param state Scheduler retained by the caller.
 * @param callback Prepared callable to transfer.
 * @param delayMs Requested delay or interval in milliseconds.
 * @param repeating Whether to rearm after invocation.
 * @return Registration handle or an empty handle if registration is unavailable.
 * @throws std::bad_alloc If registration storage cannot grow.
 */
Timer::Handle Timer::Schedule(
    const std::shared_ptr<Detail::TimerState>& state,
    Detail::TimerCallback&&                    callback,
    std::int64_t                               delayMs,
    bool                                       repeating) {
    const auto delay =
        static_cast<std::uint64_t>(std::max<std::int64_t>(repeating ? 1 : 0, delayMs));
    const auto handle = state->Schedule(std::move(callback), delay, repeating ? delay : 0);
    if (handle) {
        state->PublishWake();
    }
    return handle;
}

/**
 * @brief Cancel an active timeout or interval.
 * @param handle Handle to cancel.
 * @return True if this call canceled an active registration.
 */
bool Timer::Cancel(Handle handle) noexcept {
    const auto state = state_;
    if (!state || !state->Cancel(handle)) {
        return false;
    }
    state->PublishWake();
    return true;
}

/**
 * @brief Check handle validity in this instance.
 * @param handle Registration to check.
 * @return True if the registration is active.
 */
bool Timer::IsValid(Handle handle) const noexcept {
    const auto state = state_;
    if (!state) {
        return false;
    }
    const std::lock_guard lock(state->mutex_);
    return !state->closed_ && state->Contains(handle);
}

/**
 * @brief Count the active registrations.
 * @return Number of active timeouts and intervals.
 */
std::size_t Timer::Size() const noexcept {
    const auto state = state_;
    if (!state) {
        return 0;
    }
    const std::lock_guard lock(state->mutex_);
    return state->active_;
}

/**
 * @brief Return the time until the earliest pending callback.
 * @return Milliseconds until the callback is due, or NO_WAKEUP if none is queued.
 */
std::uint64_t Timer::NextDelay() const noexcept {
    const auto state = state_;
    return state ? state->NextDelay() : static_cast<std::uint64_t>(NO_WAKEUP);
}

/**
 * @brief Dispatch within a bounded work allowance.
 * @param workLimit Maximum number of callbacks and queue maintenance steps combined.
 * @return Number of callbacks invoked.
 * @throws Any exception from a callback or a failed queue insertion.
 */
std::size_t Timer::Tick(std::size_t workLimit) {
    const auto state = state_;
    if (!state) {
        return 0;
    }
    const ScopeExit publish([&state]() noexcept { state->PublishWake(true); });
    return state->Tick(workLimit);
}

}  // namespace XOS::Common
