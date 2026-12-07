/**
 * @file repeating-timer.h
 * @brief Schedules recurring callbacks on an owner-thread task or native loop.
 */

#ifndef COMMON_TIME_REPEATING_TIMER_H
#define COMMON_TIME_REPEATING_TIMER_H

#include "timer-scheduler.h"
#include "../functional/repeating-callback.h"

namespace XOS::Common {

/**
 * @brief A restartable periodic timer with at most one queued invocation.
 * @details Use and destroy it on the loop's owning thread. Each next delay starts when
 *          the current invocation is dispatched. Missed periods do not accumulate. A callback
 *          may reset, stop, restart or destroy this timer. The timer can outlive the loop.
 */
class RepeatingTimer final {
public:

    /**
     * @brief Callback shared by the current and queued invocations.
     */
    using Callback = RepeatingCallback<void()>;

    /**
     * @brief Create an idle timer bound to the loop's clock.
     * @param loop Scheduling loop on the calling thread.
     */
    explicit RepeatingTimer(RunLoop& loop) noexcept;

    /**
     * @brief Create an idle timer dispatched by an operating system event loop.
     * @param loop Native scheduling loop on the calling thread.
     */
    explicit RepeatingTimer(EventLooper& loop) noexcept;

    /**
     * @brief Start a periodic callback or replace the pending invocation.
     * @param interval Positive delay before the first and between subsequent dispatches.
     * @param callback Callable retained on acceptance by sharing its target.
     * @return Success, invalid_argument for an empty callback or nonpositive interval,
     *         operation_canceled for a closed loop, no_buffer_space when full, or value_too_large
     *         when no future deadline or scheduling identifier is representable.
     * @throws std::bad_alloc If the queued invocation or its entry cannot be allocated.
     */
    [[nodiscard]] Result<void, std::errc> Start(
        Deadline::Duration interval,
        const Callback&    callback);

    /**
     * @brief Move the pending invocation by the accepted interval measured from now.
     * @return Success, operation_canceled if nothing may be reset, or value_too_large
     *         if no future deadline or scheduling identifier is representable.
     */
    [[nodiscard]] Result<void, std::errc> Reset();

    /**
     * @brief Cancel the pending invocation and release its callback.
     */
    void Stop() noexcept;

    /**
     * @brief Observe whether another invocation is pending.
     * @return True when the loop may claim another invocation.
     */
    [[nodiscard]] bool IsRunning() const noexcept;

    /**
     * @brief Report the most recent explicit or automatic scheduling status.
     * @return An empty error code on success, otherwise the scheduling error.
     * @details An already claimed invocation still runs if scheduling its successor fails.
     */
    [[nodiscard]] std::errc LastScheduleError() const noexcept;

private:

    /**
     * @brief Rearm before invoking user code, which can destroy the timer.
     * @param interval Delay used for the following invocation.
     * @param callback Callable retained by the currently dispatched queue entry.
     * @throws Any exception raised by the callback.
     */
    void Fire(Deadline::Duration interval, const Callback& callback);

    /**
     * @brief Cancellation and timing state for the next invocation.
     */
    Detail::TimerScheduler scheduler_;
};

}  // namespace XOS::Common

#endif  // COMMON_TIME_REPEATING_TIMER_H
