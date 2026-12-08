/**
 * @file availability.h
 * @brief Selects the authorization constants that each Apple SDK exposes.
 */

#ifndef XOS_LOCATION_BACKEND_APPLE_AVAILABILITY_H
#define XOS_LOCATION_BACKEND_APPLE_AVAILABILITY_H

#import <TargetConditionals.h>

#if TARGET_OS_OSX
#include "../macos/availability.h"
#elif TARGET_OS_TV
#include "../tvos/availability.h"
#elif TARGET_OS_WATCH
#include "../watchos/availability.h"
#elif TARGET_OS_VISION
#include "../visionos/availability.h"
#else
#include "../ios/availability.h"
#endif

namespace XOS::Location::Detail {

/**
 * @brief Check whether Core Location has granted access for the current Apple target.
 * @param status System authorization value.
 * @return True for any granted foreground or background authorization.
 */
[[nodiscard]] inline bool IsAppleLocationAuthorized(CLAuthorizationStatus status) noexcept {
    for (const auto authorized : kGrantedAppleAuthorization) {
        if (authorized == status) {
            return true;
        }
    }
    return false;
}

}  // namespace XOS::Location::Detail

#endif  // XOS_LOCATION_BACKEND_APPLE_AVAILABILITY_H
