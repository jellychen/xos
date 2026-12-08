/**
 * @file permission.mm
 * @brief Starts the Core Location permission flow in the host application.
 */

#include "permission.h"

#include "availability.h"

#import <CoreLocation/CoreLocation.h>
#import <Foundation/Foundation.h>

namespace XOS::Location::Apple {

/**
 * @brief Request foreground authorization while retaining the prompting manager.
 * @return Empty when authorized or prompting, otherwise a permission or thread error.
 */
std::optional<Error> RequestLocationPermission() {
    if (![NSThread isMainThread]) {
        return Error::INVALID_ARGUMENT;
    }

    // Keep the authorization manager alive across the system's asynchronous prompt.
    static CLLocationManager* const manager = [[CLLocationManager alloc] init];
    switch (manager.authorizationStatus) {
    case kCLAuthorizationStatusNotDetermined:
        [manager requestWhenInUseAuthorization];
        return std::nullopt;
    case kCLAuthorizationStatusRestricted:
    case kCLAuthorizationStatusDenied:     return Error::PERMISSION_DENIED;
    default:
        return Detail::IsAppleLocationAuthorized(manager.authorizationStatus)
                   ? std::optional<Error>{}
                   : std::optional<Error>{Error::PLATFORM_ERROR};
    }
}

}  // namespace XOS::Location::Apple
