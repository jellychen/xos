/**
 * @file one-shot-timer.cc
 * @brief Implements one-shot scheduling with direct transfer of the user callback.
 */

#include "one-shot-timer.h"

namespace XOS::Common {

/**
 * @brief Bind an idle timer to the owner loop.
 * @param loop Loop on the calling thread.
 */
OneShotTimer::OneShotTimer(RunLoop& loop) noexcept : scheduler_(loop, false) {
}

/**
 * @brief Bind an idle timer to the native event loop.
 * @param loop Native scheduling loop on the calling thread.
 */
OneShotTimer::OneShotTimer(EventLooper& loop) noexcept : scheduler_(loop, false) {
}

/**
 * @brief Schedule one move-only callback without an adapter allocation.
 * @param delay Relative time to eligibility.
 * @param callback Callback transferred only on success.
 * @return Success or a scheduling error.
 * @throws std::bad_alloc If inserting a new entry fails.
 */
Result<void, std::errc> OneShotTimer::Start(
    Deadline::Duration     delay,
    OnceCallback<void()>&& callback) {
    return scheduler_.Schedule(delay, &callback);
}

/**
 * @brief Move the current invocation to its original delay from now.
 * @return Success or the reason no pending deadline could be moved.
 */
Result<void, std::errc> OneShotTimer::Reset() {
    return scheduler_.Reset();
}

/**
 * @brief Cancel pending work and release its stored callback.
 */
void OneShotTimer::Stop() noexcept {
    scheduler_.Stop();
}

/**
 * @brief Observe whether one invocation is queued.
 * @return True if the invocation may still be claimed.
 */
bool OneShotTimer::IsRunning() const noexcept {
    return scheduler_.IsRunning();
}

}  // namespace XOS::Common
