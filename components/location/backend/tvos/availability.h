/**
 * @file availability.h
 * @brief Selects the Core Location authorization states exposed by the tvos SDK.
 */

#ifndef XOS_LOCATION_BACKEND_TVOS_AVAILABILITY_H
#define XOS_LOCATION_BACKEND_TVOS_AVAILABILITY_H

#import <CoreLocation/CoreLocation.h>

#define XOS_LOCATION_APPLE_ONE_SHOT 1

namespace XOS::Location::Detail {

/**
 * @brief Authorization states that allow a foreground location request on this platform.
 */
inline constexpr CLAuthorizationStatus kGrantedAppleAuthorization[] = {
    kCLAuthorizationStatusAuthorizedAlways,
    kCLAuthorizationStatusAuthorizedWhenInUse};

}  // namespace XOS::Location::Detail

#endif  // XOS_LOCATION_BACKEND_TVOS_AVAILABILITY_H
