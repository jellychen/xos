/**
 * @file apple-status.h
 * @brief Adapts CoreBluetooth and Foundation system status for Apple targets.
 */

#ifndef NXR_PLATFORM_APPLE_STATUS_H
#define NXR_PLATFORM_APPLE_STATUS_H

#include "status-internal.h"

#import <CoreBluetooth/CoreBluetooth.h>
#import <Foundation/Foundation.h>

#include <atomic>

/**
 * @brief Publishes CoreBluetooth radio changes from the main-queue manager delegate.
 */
@interface NXRPlatformBluetoothObserver : NSObject <CBCentralManagerDelegate>
@end

namespace XOS::Platform::Internal {
namespace {

/**
 * @brief Last radio state published by CoreBluetooth for readers on any worker thread.
 */
std::atomic<CBManagerState> bluetooth_state{CBManagerStateUnknown};

/**
 * @brief Schedules the process-wide Bluetooth observer once on the Apple main queue, where its
 * delegate and manager remain alive.
 */
void StartBluetoothObserver() {
    static dispatch_once_t once;
    dispatch_once(&once, ^{
      dispatch_async(dispatch_get_main_queue(), ^{
        static NXRPlatformBluetoothObserver* observer = [NXRPlatformBluetoothObserver new];
        static CBCentralManager*             manager =
            [[CBCentralManager alloc] initWithDelegate:observer
                                                 queue:dispatch_get_main_queue()
                                               options:@{
                                                   CBCentralManagerOptionShowPowerAlertKey : @NO
                                               }];
        bluetooth_state.store(manager.state);
      });
    });
}

/**
 * @brief Checks the host usage description and the current CoreBluetooth authorization without
 * starting the observer.
 * @return The platform availability or the authorization state that blocks Bluetooth reads.
 */
Availability AppleBluetoothAccess() {
    @autoreleasepool {
        if (@available(macOS 10.15, iOS 13.1, watchOS 6.0, tvOS 13.0, *)) {
            if (![NSBundle.mainBundle
                    objectForInfoDictionaryKey:@"NSBluetoothAlwaysUsageDescription"]) {
                return Availability::UNAVAILABLE;
            }
            switch (CBManager.authorization) {
            case CBManagerAuthorizationAllowedAlways: return Availability::AVAILABLE;
            case CBManagerAuthorizationNotDetermined:
            case CBManagerAuthorizationRestricted:
            case CBManagerAuthorizationDenied:        return Availability::AUTHORIZATION_REQUIRED;
            }
        }
        return Availability::UNSUPPORTED;
    }
}

/**
 * @brief Starts CoreBluetooth authorization when the host has a usage description and the system
 * can still grant access.
 * @return Success when observation was requested, or an unsupported, unavailable or permission
 * error.
 */
ActionResult RequestAppleBluetoothAccess() {
    @autoreleasepool {
        const auto availability = AppleBluetoothAccess();
        if (availability == Availability::UNSUPPORTED) {
            return Unsupported();
        }
        if (availability == Availability::UNAVAILABLE) {
            return Unavailable("The host bundle requires a Bluetooth usage description");
        }
        if (@available(macOS 10.15, iOS 13.1, watchOS 6.0, tvOS 13.0, *)) {
            const auto permission = CBManager.authorization;
            if (permission == CBManagerAuthorizationDenied ||
                permission == CBManagerAuthorizationRestricted) {
                return Error{
                    ErrorCode::PERMISSION_DENIED, "Allow Bluetooth access in system settings"};
            }
        }
        StartBluetoothObserver();
        return std::monostate{};
    }
}

/**
 * @brief Reads the most recent CoreBluetooth state after checking authorization and scheduling the
 * native observer.
 * @return Cached radio state, initially unknown, or the reason access is unavailable.
 */
Result<BluetoothStatus> AppleBluetoothStatus() {
    const auto availability = AppleBluetoothAccess();
    if (availability != Availability::AVAILABLE) {
        if (availability == Availability::AUTHORIZATION_REQUIRED) {
            return Error{ErrorCode::PERMISSION_DENIED, "Bluetooth access is required"};
        }
        return availability == Availability::UNSUPPORTED
                   ? Unsupported()
                   : Unavailable("The host bundle requires a Bluetooth usage description");
    }
    StartBluetoothObserver();
    switch (bluetooth_state.load()) {
    case CBManagerStatePoweredOff:  return BluetoothStatus{BluetoothState::OFF, {}};
    case CBManagerStatePoweredOn:   return BluetoothStatus{BluetoothState::ON, {}};
    case CBManagerStateUnsupported: return BluetoothStatus{BluetoothState::UNAVAILABLE, {}};
    case CBManagerStateUnauthorized:
        return Error{ErrorCode::PERMISSION_DENIED, "Bluetooth access is required"};
    default: return BluetoothStatus{};
    }
}

/**
 * @brief Adds the Foundation time-zone identifier and UTC offset for the sampled instant.
 * @param clock The clock snapshot whose UTC time has already been filled.
 */
void AppleClockStatus(ClockStatus& clock) {
    @autoreleasepool {
        const auto  seconds = std::chrono::duration<double>(clock.utc_.time_since_epoch()).count();
        NSDate*     timestamp = [NSDate dateWithTimeIntervalSince1970:seconds];
        NSTimeZone* timezone  = NSTimeZone.localTimeZone;
        if (const char* name = timezone.name.UTF8String) {
            clock.time_zone_ = name;
        }
        clock.utc_offset_ = std::chrono::seconds([timezone secondsFromGMTForDate:timestamp]);
    }
}

}  // namespace
}  // namespace XOS::Platform::Internal

@implementation NXRPlatformBluetoothObserver

/**
 * @brief Stores the radio state and wakes Bluetooth subscribers from the CoreBluetooth delegate
 * callback.
 * @param central The manager reporting its current state on the main queue.
 */
- (void)centralManagerDidUpdateState:(CBCentralManager*)central {
    XOS::Platform::Internal::bluetooth_state.store(central.state);
    XOS::Platform::Internal::PublishStatusSignal(XOS::Platform::StatusTopic::BLUETOOTH);
}

@end

#endif  // NXR_PLATFORM_APPLE_STATUS_H
