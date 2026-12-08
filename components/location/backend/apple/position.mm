/**
 * @file position.mm
 * @brief Acquires a position on the calling thread's Core Location run loop.
 */

#include "../backend.h"
#include "availability.h"

#include <algorithm>
#include <cmath>
#include <thread>

#import <CoreLocation/CoreLocation.h>
#import <Foundation/Foundation.h>

/**
 * @brief Receives Core Location events on the manager's creating thread.
 */
@interface NXRLocationDelegate : NSObject <CLLocationManagerDelegate> {
@public
    /**
     * @brief Oldest allowed fix, set before asking Core Location for updates.
     */
    std::chrono::system_clock::time_point earliest_;

    /**
     * @brief First usable position or a terminal error.
     */
    std::optional<XOS::Location::PositionResult> result_;

#if defined(XOS_LOCATION_APPLE_ONE_SHOT)
    /**
     * @brief Whether the current tvOS request still has a pending delegate event.
     */
    bool pending_;
#endif
}
@end

@implementation NXRLocationDelegate

/**
 * @brief Convert the newest acceptable Core Location fix to the public position type.
 * @param manager Manager delivering the event.
 * @param locations Positions ordered from oldest to newest.
 */
- (void)locationManager:(CLLocationManager*)manager
     didUpdateLocations:(NSArray<CLLocation*>*)locations {
    using namespace XOS::Location;
    static_cast<void>(manager);
#if defined(XOS_LOCATION_APPLE_ONE_SHOT)
    pending_ = false;
#endif
    if (result_) {
        return;
    }
    for (CLLocation* location in [locations reverseObjectEnumerator]) {
        const auto seconds = location.timestamp.timeIntervalSince1970;
        if (!std::isfinite(seconds) || std::abs(seconds) >= 9.0e9 ||
            !std::isfinite(location.horizontalAccuracy) || location.horizontalAccuracy < 0) {
            continue;
        }
        Position fix;
        fix.latitude_  = location.coordinate.latitude;
        fix.longitude_ = location.coordinate.longitude;
        fix.timestamp_ = std::chrono::system_clock::time_point(
            std::chrono::duration_cast<std::chrono::system_clock::duration>(
                std::chrono::duration<double>(seconds)));
        if (!Detail::IsUsable(fix, earliest_)) {
            continue;
        }
        fix.horizontal_accuracy_meters_ = location.horizontalAccuracy;
        if (std::isfinite(location.verticalAccuracy) && location.verticalAccuracy >= 0 &&
            std::isfinite(location.altitude)) {
            fix.vertical_accuracy_meters_ = location.verticalAccuracy;
            fix.altitude_meters_          = location.altitude;
        }
        if (std::isfinite(location.speed) && location.speed >= 0) {
            fix.speed_meters_per_second_ = location.speed;
        }
        if (location.course >= 0 && location.course < 360) {
            fix.course_degrees_ = location.course;
        }
        result_.emplace(PositionResult::Success(fix));
        break;
    }
}

/**
 * @brief Record errors that cannot be resolved by waiting for a satellite signal.
 * @param manager Manager delivering the error.
 * @param error Core Location failure details borrowed for the callback.
 */
- (void)locationManager:(CLLocationManager*)manager didFailWithError:(NSError*)error {
    using namespace XOS::Location;
    static_cast<void>(manager);
#if defined(XOS_LOCATION_APPLE_ONE_SHOT)
    pending_ = false;
#endif
    if (result_ || error.code == kCLErrorLocationUnknown) {
        return;
    }
    result_.emplace(
        PositionResult::Failure(
            error.code == kCLErrorDenied ? Error::PERMISSION_DENIED : Error::PROVIDER_UNAVAILABLE));
}

@end

namespace XOS::Location::Detail {

/**
 * @brief Run the manager's event loop until a valid fix, cancellation, or timeout.
 * @param options Accuracy and cache preferences.
 * @param deadline End of the total acquisition budget.
 * @param stop Shared cancellation handle.
 * @return Core Location fix or a typed failure.
 */
PositionResult
GetSystemPosition(const RequestOptions& options, Deadline deadline, const Cancellation& stop) {
    @autoreleasepool {
        // Core Location binds delegate delivery to the run loop of its creating thread.
        CLLocationManager* manager = [[CLLocationManager alloc] init];
        if (![CLLocationManager locationServicesEnabled]) {
            return PositionResult::Failure(Error::SERVICE_DISABLED);
        }
        switch (manager.authorizationStatus) {
        case kCLAuthorizationStatusNotDetermined:
            return PositionResult::Failure(Error::PERMISSION_REQUIRED);
        case kCLAuthorizationStatusDenied:
        case kCLAuthorizationStatusRestricted:
            return PositionResult::Failure(Error::PERMISSION_DENIED);
        default: break;
        }

        NXRLocationDelegate* listener = [[NXRLocationDelegate alloc] init];
        listener->earliest_           = EarliestFix(options, deadline);
        manager.delegate              = listener;
        manager.desiredAccuracy =
            options.high_accuracy_ ? kCLLocationAccuracyBest : kCLLocationAccuracyHundredMeters;

#if !defined(XOS_LOCATION_APPLE_ONE_SHOT)
        [manager startUpdatingLocation];
#else
        auto retryAt = std::chrono::steady_clock::now();
#endif
        while (!listener->result_ && !stop.IsCancelled()) {
            const auto wait = std::min(Remaining(deadline), std::chrono::milliseconds(25));
            if (wait.count() == 0) {
                break;
            }
#if defined(XOS_LOCATION_APPLE_ONE_SHOT)
            // A stale fix or transient failure can be retried once the prior event arrives.
            const auto now = std::chrono::steady_clock::now();
            if (!listener->pending_ && now >= retryAt) {
                listener->pending_ = true;
                retryAt            = now + std::chrono::seconds(1);
                [manager requestLocation];
            }
#endif
            const auto run = CFRunLoopRunInMode(
                kCFRunLoopDefaultMode, std::chrono::duration<double>(wait).count(), false);
            if (run == kCFRunLoopRunFinished) {
                // An empty run loop returns immediately during provider startup or teardown.
                std::this_thread::sleep_for(std::min(wait, Remaining(deadline)));
            }
        }

        manager.delegate = nil;
#if !defined(XOS_LOCATION_APPLE_ONE_SHOT)
        [manager stopUpdatingLocation];
#endif
        if (listener->result_) {
            return *listener->result_;
        }
        return PositionResult::Failure(stop.IsCancelled() ? Error::CANCELLED : Error::TIMED_OUT);
    }
}

/**
 * @brief Query Core Location's switch and current application authorization.
 * @param status Output snapshot.
 */
void QuerySystemStatus(LocationStatus& status) {
    @autoreleasepool {
        status.services_           = [CLLocationManager locationServicesEnabled]
                                         ? LocationServiceStatus::ENABLED
                                         : LocationServiceStatus::DISABLED;
        CLLocationManager* manager = [[CLLocationManager alloc] init];
        switch (manager.authorizationStatus) {
        case kCLAuthorizationStatusNotDetermined:
            status.permission_ = LocationPermissionStatus::NOT_REQUESTED;
            break;
        case kCLAuthorizationStatusRestricted:
        case kCLAuthorizationStatusDenied:
            status.permission_ = LocationPermissionStatus::DENIED;
            break;
        default:
            if (IsAppleLocationAuthorized(manager.authorizationStatus)) {
                status.permission_ = LocationPermissionStatus::GRANTED;
            }
            break;
        }
    }
}

}  // namespace XOS::Location::Detail
