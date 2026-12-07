/**
 * @file one-shot-timer.h
 * @brief Schedules a single cancellation-safe callback on a task or native loop.
 */

#ifndef COMMON_TIME_ONE_SHOT_TIMER_H
#define COMMON_TIME_ONE_SHOT_TIMER_H

#include "timer-scheduler.h"

namespace XOS::Common {

/**
 * @brief A restartable one-shot timer tied to an owner-thread loop.
 * @details Use and destroy the timer on the loop's owning thread. The timer can outlive the
 *          loop. Canceling, replacing, or destroying a timer releases pending work. A callback
 *          already executing may start the timer again or destroy it.
 */
class OneShotTimer final {
public:

    /**
     * @brief Create an idle timer bound to the loop's clock.
     * @param loop Scheduling loop on the calling thread.
     */
    explicit OneShotTimer(RunLoop& loop) noexcept;

    /**
     * @brief Create an idle timer dispatched by an operating system event loop.
     * @param loop Native scheduling loop on the calling thread.
     */
    explicit OneShotTimer(EventLooper& loop) noexcept;

    /**
     * @brief Schedule a callback, replacing a pending invocation when accepted.
     * @param delay Time from scheduling. Nonpositive values are immediately eligible.
     * @param callback Move-only callback retained by the caller on rejection.
     * @return Success, invalid_argument for an empty callback, no_buffer_space when full,
     *         operation_canceled when the loop is closed, or value_too_large if IDs are exhausted.
     * @throws std::bad_alloc If a new queue entry cannot be allocated.
     */
    [[nodiscard]] Result<void, std::errc> Start(
        Deadline::Duration     delay,
        OnceCallback<void()>&& callback);

    /**
     * @brief Move the pending invocation to the original delay measured from now.
     * @return Success, operation_canceled if no invocation is pending, or value_too_large
     *         if scheduling identifiers are exhausted.
     */
    [[nodiscard]] Result<void, std::errc> Reset();

    /**
     * @brief Cancel the pending invocation and release its callback.
     */
    void Stop() noexcept;

    /**
     * @brief Check whether the callback is pending and eligible for future execution.
     * @return True for an unclaimed invocation. A one-shot callback sees false when it runs.
     */
    [[nodiscard]] bool IsRunning() const noexcept;

private:

    /**
     * @brief Cancellation and timing state for the pending callback.
     */
    Detail::TimerScheduler scheduler_;
};

}  // namespace XOS::Common

#endif  // COMMON_TIME_ONE_SHOT_TIMER_H
