/**
 * @file timer-scheduler.h
 * @brief Owns the single pending registration shared by the timer types.
 */

#ifndef COMMON_TIME_TIMER_SCHEDULER_H
#define COMMON_TIME_TIMER_SCHEDULER_H

#include "deadline.h"
#include "../functional/once-callback.h"
#include "../thread/task-ticket.h"
#include "../types/result.h"

#include <cstdint>
#include <memory>
#include <system_error>

namespace XOS::Common {
class EventLooper;
class RunLoop;
class SequencedTaskRunner;
}

namespace XOS::Common::Detail {

/**
 * @brief A thread-affine owner of one weak queue registration.
 */
class TimerScheduler final {
public:

    /**
     * @brief Bind to an existing owner-thread loop without retaining its lifetime.
     * @param loop Loop on the calling thread.
     * @param repeating True when the timer requires a strictly future deadline.
     */
    TimerScheduler(RunLoop& loop, bool repeating) noexcept;

    /**
     * @brief Bind to the task queue of a native event loop.
     * @param loop Native event loop on the calling thread.
     * @param repeating True when the timer requires a strictly future deadline.
     */
    TimerScheduler(EventLooper& loop, bool repeating) noexcept;

    /**
     * @brief Prevent rearming during destruction and release the queued callback.
     */
    ~TimerScheduler();

    /**
     * @brief Disallow sharing ownership of one registration.
     * @param other Scheduler that would otherwise be copied.
     */
    TimerScheduler(const TimerScheduler& other) = delete;

    /**
     * @brief Disallow replacing an owning registration.
     * @param other Scheduler that would otherwise be copied.
     * @return This scheduler.
     */
    TimerScheduler& operator=(const TimerScheduler& other) = delete;

    /**
     * @brief Verify that the current thread owns this timer.
     */
    void CheckThread() const noexcept;

    /**
     * @brief Schedule a replacement or postpone the current invocation.
     * @param delay Time from acceptance.
     * @param replacement New callback, or null to move the existing invocation.
     * @return Success or a queue or input error.
     * @throws std::bad_alloc If a new entry cannot be allocated.
     */
    [[nodiscard]] Result<void, std::errc> Schedule(
        Deadline::Duration    delay,
        OnceCallback<void()>* replacement);

    /**
     * @brief Reapply the last successful delay to the pending callback.
     * @return Success or a queue error.
     */
    [[nodiscard]] Result<void, std::errc> Reset();

    /**
     * @brief Clear the registration before destroying any queued captures.
     */
    void Stop() noexcept;

    /**
     * @brief Observe whether the underlying queue still owns the invocation.
     * @return True while an invocation may run.
     */
    [[nodiscard]] bool IsRunning() const noexcept;

    /**
     * @brief Access the most recent scheduling status.
     * @return Empty status or the most recent scheduling error.
     */
    [[nodiscard]] std::errc LastScheduleError() const noexcept;

    /**
     * @brief Record a scheduling failure before task construction finishes.
     * @param error Error reported by the timer's callback allocation.
     */
    void SetScheduleError(std::errc error) noexcept;

private:

    /**
     * @brief Borrow the dispatch queue of an owner-thread task runner.
     * @param runner Posting handle obtained from an owner-thread loop.
     * @param repeating True when the timer requires a strictly future deadline.
     */
    TimerScheduler(const SequencedTaskRunner& runner, bool repeating) noexcept;

    // The weak queue and thread identity remain usable after the loop is destroyed.

    /**
     * @brief Weak reference to the queue that schedules timer callbacks.
     */
    std::weak_ptr<TaskQueueState> queue_;

    /**
     * @brief Physical thread token used to enforce owner-thread access.
     */
    const std::uint64_t owning_thread_;

    /**
     * @brief Whether a successful invocation posts the next occurrence.
     */
    const bool repeating_;

    // Only the owner thread writes the ticket, accepted delay and scheduling status.

    /**
     * @brief Cancellation handle for the currently queued occurrence.
     */
    TaskTicket ticket_;

    /**
     * @brief Monotonic interval used for scheduling and rescheduling.
     */
    Deadline::Duration delay_{};

    /**
     * @brief Most recent scheduling error, or the zero value after success.
     */
    std::errc last_schedule_error_{};
};

}  // namespace XOS::Common::Detail

#endif  // COMMON_TIME_TIMER_SCHEDULER_H
