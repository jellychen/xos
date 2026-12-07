/**
 * @file repeating-timer.cc
 * @brief Rearms a periodic callback without copying its target or retaining the loop.
 */

#include "repeating-timer.h"

#include <new>

namespace XOS::Common {

/**
 * @brief Bind an idle timer to the calling thread's loop.
 * @param loop Scheduling loop.
 */
RepeatingTimer::RepeatingTimer(RunLoop& loop) noexcept : scheduler_(loop, true) {
}

/**
 * @brief Bind an idle repeating timer to the native event loop.
 * @param loop Native scheduling loop on the calling thread.
 */
RepeatingTimer::RepeatingTimer(EventLooper& loop) noexcept : scheduler_(loop, true) {
}

/**
 * @brief Queue one invocation that retains the user's callable and interval.
 * @param interval Positive time until eligibility.
 * @param callback User callable to share across invocations.
 * @return Success or a scheduling error.
 * @throws std::bad_alloc If scheduling storage cannot be allocated.
 */
Result<void, std::errc> RepeatingTimer::Start(
    Deadline::Duration interval,
    const Callback&    callback) {
    scheduler_.CheckThread();
    if (!callback || interval <= Deadline::Duration::zero()) {
        scheduler_.SetScheduleError(std::errc::invalid_argument);
        return Result<void, std::errc>::Failure(std::errc::invalid_argument);
    }
    try {
        OnceCallback<void()> task([this, interval, callback] { Fire(interval, callback); });
        return scheduler_.Schedule(interval, &task);
    } catch (const std::bad_alloc&) {
        scheduler_.SetScheduleError(std::errc::not_enough_memory);
        throw;
    }
}

/**
 * @brief Move the next invocation by the active interval.
 * @return Success or the scheduling error.
 */
Result<void, std::errc> RepeatingTimer::Reset() {
    return scheduler_.Reset();
}

/**
 * @brief Cancel the next invocation without interrupting the dispatched callback.
 */
void RepeatingTimer::Stop() noexcept {
    scheduler_.Stop();
}

/**
 * @brief Observe the state of the next invocation.
 * @return True when the next invocation is still pending.
 */
bool RepeatingTimer::IsRunning() const noexcept {
    return scheduler_.IsRunning();
}

/**
 * @brief Read the last scheduling status.
 * @return Empty status or a scheduling error.
 */
std::errc RepeatingTimer::LastScheduleError() const noexcept {
    return scheduler_.LastScheduleError();
}

/**
 * @brief Rearm before calling user code so the callback may operate on the next invocation.
 * @param interval Delay before the next invocation.
 * @param callback Current user callable retained by the dispatched entry.
 * @throws Any exception raised by the callback.
 */
void RepeatingTimer::Fire(Deadline::Duration interval, const Callback& callback) {
    try {
        static_cast<void>(Start(interval, callback));
    } catch (const std::bad_alloc&) {
        // The already dispatched occurrence is still owed to the caller.
    }
    callback.Run();
}

}  // namespace XOS::Common
