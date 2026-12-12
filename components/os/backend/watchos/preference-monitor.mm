/**
 * @file preference-monitor.mm
 * @brief Observes watchOS locale changes without periodic wakeups.
 */

#include "../system-preferences.h"

#import <Foundation/Foundation.h>

namespace XOS::OS::Detail {
namespace {

/**
 * @brief Callback installed once before enabling the notification observer.
 */
void (*refreshPreferences)() = nullptr;

/**
 * @brief Shared locale observer, protected by the preference registration lock.
 */
id localeObserver = nil;

}  // namespace

/**
 * @brief Prepare the native callback before a subscription becomes visible.
 * @param poll Refreshes the current native values and drains notifications.
 * @return Success after preparing notification delivery.
 */
Result<void> StartSystemPreferenceMonitor(void (*poll)()) {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      refreshPreferences = poll;
    });
    return Result<void>::Success();
}

/**
 * @brief Follow system locale notifications only while native values are observed.
 * @param active Whether a subscription depends on a native provider.
 */
void SetSystemPreferencePolling(bool active) noexcept {
    @autoreleasepool {
        auto* center = NSNotificationCenter.defaultCenter;
        if (active) {
            localeObserver = [center addObserverForName:NSCurrentLocaleDidChangeNotification
                                                 object:nil
                                                  queue:NSOperationQueue.mainQueue
                                             usingBlock:^(NSNotification*) {
                                               try {
                                                   refreshPreferences();
                                               } catch (...) {
                                                   /* Keep exceptions inside the native callback. */
                                               }
                                             }];
        } else if (localeObserver) {
            [center removeObserver:localeObserver];
            localeObserver = nil;
        }
    }
}

}  // namespace XOS::OS::Detail
