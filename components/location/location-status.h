/**
 * @file location-status.h
 * @brief Reports system support, the location switch, and application authorization.
 */

#ifndef XOS_LOCATION_LOCATION_STATUS_H
#define XOS_LOCATION_LOCATION_STATUS_H

#include "request-future.h"
#include "system-support.h"

#include <functional>
#include <utility>

namespace XOS::Location {

/**
 * @brief State of the system's location service switch.
 */
enum class LocationServiceStatus {
    /**
     * @brief System location services are enabled.
     */
    ENABLED,
    /**
     * @brief System location services are disabled.
     */
    DISABLED,
    /**
     * @brief The host cannot inspect the switch or its service is unavailable.
     */
    UNKNOWN,
};

/**
 * @brief Application authorization for system positioning.
 */
enum class LocationPermissionStatus {
    /**
     * @brief The application has location access.
     */
    GRANTED,
    /**
     * @brief System policy or user settings deny this application's access.
     */
    DENIED,
    /**
     * @brief The platform reports that the next access request can prompt the user.
     */
    NOT_REQUESTED,
    /**
     * @brief The platform has not disclosed whether access has been granted.
     */
    UNKNOWN,
};

/**
 * @brief Independent capability, service, and permission checks.
 */
struct LocationStatus {
    /**
     * @brief Support for system positioning, independent of external GPS feeds.
     */
    XOS::SystemSupport support_ = XOS::SystemSupport::UNSUPPORTED;

    /**
     * @brief Runtime status of the system location switch.
     */
    LocationServiceStatus services_ = LocationServiceStatus::UNKNOWN;

    /**
     * @brief Runtime location authorization for the caller.
     */
    LocationPermissionStatus permission_ = LocationPermissionStatus::UNKNOWN;
};

/**
 * @brief Inspect the current system and app without prompting for location access.
 * @return Capability, service state, and permission. An undisclosed state is UNKNOWN.
 */
[[nodiscard]] LocationStatus GetLocationStatus() noexcept;

/**
 * @brief Status snapshot or asynchronous dispatch error.
 */
using LocationStatusResult = Common::Result<LocationStatus, Error>;

/**
 * @brief Owned callback and pollable future for runtime status.
 */
using LocationStatusCallback = std::function<void(LocationStatusResult)>;
using LocationStatusFuture   = RequestFuture<LocationStatus>;

/**
 * @brief Inspect the system in the background without prompting for permission.
 * @return Promise-backed future containing the status snapshot.
 * @throws std::bad_alloc If promise storage cannot be allocated.
 */
[[nodiscard]] LocationStatusFuture GetLocationStatusAsync();

/**
 * @brief Inspect the system and deliver a status snapshot once.
 * @details The callback can run on a worker or event loop. Immediate failures and threadless
 *          host queries can complete inline. No permission prompt is displayed.
 * @param callback Completion receiving the snapshot or scheduling failure.
 * @return False when the caller supplies an empty callback.
 */
bool GetLocationStatusWithCallback(LocationStatusCallback callback);

/**
 * @brief Query the system asynchronously and pass the status result to a callback.
 * @param callback Completion receiving the snapshot or scheduling failure.
 * @return True when a nonempty callback was submitted.
 * @see GetLocationStatusWithCallback for the callback's execution context.
 */
inline bool GetLocationStatusAsync(LocationStatusCallback callback) {
    return GetLocationStatusWithCallback(std::move(callback));
}

}  // namespace XOS::Location

#endif  // XOS_LOCATION_LOCATION_STATUS_H
