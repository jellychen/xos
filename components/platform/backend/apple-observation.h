/**
 * @file apple-observation.h
 * @brief Owns Foundation notification registrations and declares the calendar observer.
 */

#ifndef NXR_PLATFORM_BACKEND_APPLE_OBSERVATION_H
#define NXR_PLATFORM_BACKEND_APPLE_OBSERVATION_H

#include "status-internal.h"

#import <Foundation/Foundation.h>

namespace XOS::Platform::Internal {

/**
 * @brief Owns the notification center tokens that keep Apple status callbacks active.
 */
struct FoundationObservation {
    /**
     * @brief Observer tokens kept until the status registration closes.
     */
    NSMutableArray* tokens_ = [NSMutableArray array];

    /**
     * @brief Unregisters every observer owned by the token.
     */
    ~FoundationObservation() {
        @autoreleasepool {
            NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
            for (id token in tokens_) {
                [center removeObserver:token];
            }
        }
    }

    /**
     * @brief Registers a callback for a local Foundation notification.
     * @param name Foundation notification name.
     * @param sender Optional sender to match.
     * @param signal Callback that marks the subscription ready to refresh.
     * @param reason Reason passed to the worker when the notification arrives.
     * @return True when the notification center accepted the registration.
     */
    bool Add(
        NSString*    name,
        id           sender,
        SignalStatus signal,
        StatusSignal reason = StatusSignal::REFRESH) {
        id token = [NSNotificationCenter.defaultCenter addObserverForName:name
                                                                   object:sender
                                                                    queue:nil
                                                               usingBlock:^(NSNotification*) {
                                                                 signal(reason);
                                                               }];
        if (token) {
            @try {
                [tokens_ addObject:token];
            } @catch (NSException*) {
                [NSNotificationCenter.defaultCenter removeObserver:token];
                @throw;
            }
        }
        return token != nil;
    }
};

/**
 * @brief Observes changes to the wall clock and time zone.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
inline NativeObservation ObserveAppleClock(SignalStatus signal) {
    @autoreleasepool {
        auto observation = std::make_shared<FoundationObservation>();
        observation->Add(
            NSSystemClockDidChangeNotification, nil, signal, StatusSignal::CLOCK_ADJUSTED);
        observation->Add(NSSystemTimeZoneDidChangeNotification, nil, std::move(signal));
        return {ObservationSource::NATIVE_AND_SAMPLED, std::move(observation)};
    }
}

/**
 * @brief Reads access to the calendar and reminders stores.
 * @return The current snapshot or an error describing the provider failure.
 */
Result<CalendarStatus> AppleCalendarStatus();
/**
 * @brief Observes EventKit store invalidation.
 * @param signal Callback that marks the subscription ready to refresh.
 * @return Owning token for the native registration, or an empty token when unavailable.
 */
NativeObservation ObserveAppleCalendar(SignalStatus signal);

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_APPLE_OBSERVATION_H
