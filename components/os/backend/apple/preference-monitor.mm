/**
 * @file preference-monitor.mm
 * @brief Samples UIKit preferences on the main queue while observers need native values.
 */

#include "../system-preferences.h"

#import <Foundation/Foundation.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Create the shared, initially idle timer with main-queue delivery.
 * @param poll Refreshes the active channels and drains queued notifications.
 * @return Activated timer or null if dispatch could not allocate a source.
 */
dispatch_source_t CreateTimer(void (*poll)()) {
    auto timer =
        dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, dispatch_get_main_queue());
    if (timer) {
        dispatch_source_set_event_handler(timer, ^{
          @autoreleasepool {
              try {
                  poll();
              } catch (...) {
                  /* An exception must never escape a dispatch callback. */
              }
          }
        });
        dispatch_resume(timer);
    }
    return timer;
}

/**
 * @brief Shared timer created before the first subscription can request native samples.
 */
dispatch_source_t preferenceTimer = nullptr;

}  // namespace

/**
 * @brief Prepare main-thread polling before publishing the first registration.
 * @param poll Callback that refreshes the current native preferences.
 * @return Success or a timer creation error.
 */
Result<void> StartSystemPreferenceMonitor(void (*poll)()) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      preferenceTimer = CreateTimer(poll);
    });
    return preferenceTimer
               ? Result<void>::Success()
               : Result<void>::Failure(std::make_error_code(std::errc::not_enough_memory));
}

/**
 * @brief Arm or park the timer without waiting for a main-thread callback.
 * @param active Whether any subscription needs native samples.
 */
void SetSystemPreferencePolling(bool active) noexcept {
    constexpr auto kInterval = 500 * NSEC_PER_MSEC;
    const auto start = active ? dispatch_time(DISPATCH_TIME_NOW, kInterval) : DISPATCH_TIME_FOREVER;
    dispatch_source_set_timer(preferenceTimer, start, kInterval, 50 * NSEC_PER_MSEC);
}

}  // namespace XOS::OS::Detail
