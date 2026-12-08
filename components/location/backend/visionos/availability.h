/**
 * @file availability.h
 * @brief Selects the Core Location authorization states exposed by the visionos SDK.
 */

#ifndef XOS_LOCATION_BACKEND_VISIONOS_AVAILABILITY_H
#define XOS_LOCATION_BACKEND_VISIONOS_AVAILABILITY_H

#import <CoreLocation/CoreLocation.h>

namespace XOS::Location::Detail {

/**
 * @brief Authorization states that allow a foreground location request on this platform.
 */
inline constexpr CLAuthorizationStatus kGrantedAppleAuthorization[] = {
    kCLAuthorizationStatusAuthorizedWhenInUse};

}  // namespace XOS::Location::Detail

#endif  // XOS_LOCATION_BACKEND_VISIONOS_AVAILABILITY_H
