/**
 * @file permission.h
 * @brief Requests foreground Core Location authorization from an Apple application.
 */

#ifndef XOS_LOCATION_BACKEND_APPLE_PERMISSION_H
#define XOS_LOCATION_BACKEND_APPLE_PERMISSION_H

#include "../../error.h"

#include <optional>

namespace XOS::Location::Apple {

/**
 * @brief Start the system permission prompt when authorization is undecided.
 * @details Call on the foreground application's main thread with its usage strings configured.
 *          A successful launch does not wait for the user's decision.
 * @return Empty when authorized or when a prompt was requested, otherwise a typed failure.
 */
[[nodiscard]] std::optional<Error> RequestLocationPermission();

}  // namespace XOS::Location::Apple

#endif  // XOS_LOCATION_BACKEND_APPLE_PERMISSION_H
