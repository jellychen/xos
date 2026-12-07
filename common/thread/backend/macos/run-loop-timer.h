/**
 * @file run-loop-timer.h
 * @brief Declares the native Foundation timer factory for macOS.
 */

#ifndef COMMON_THREAD_BACKEND_MACOS_RUN_LOOP_TIMER_H
#define COMMON_THREAD_BACKEND_MACOS_RUN_LOOP_TIMER_H

#include <CoreFoundation/CoreFoundation.h>

namespace XOS::Common::Detail {

/**
 * @brief Create a reusable Foundation timer for a run loop to arm.
 * @param interval Positive native timer interval, in seconds.
 * @param fire Callback invoked on the timer's run loop.
 * @param context Borrowed callback context valid until invalidation.
 * @return Retained CFRunLoopTimer reference, or null if creation failed.
 */
[[nodiscard]] CFRunLoopTimerRef
CreateMacRunLoopTimer(CFTimeInterval interval, CFRunLoopTimerCallBack fire, void* context);

}  // namespace XOS::Common::Detail

#endif  // COMMON_THREAD_BACKEND_MACOS_RUN_LOOP_TIMER_H
