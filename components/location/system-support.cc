/**
 * @file system-support.cc
 * @brief Classifies the backend selected at build time.
 */

#include "system-support.h"

namespace XOS::Location {

/**
 * @brief Report support independently of device availability and permission.
 * @return Build support for system or externally supplied fixes.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_LOCATION_NATIVE) ||   \
    (defined(XOS_LOCATION_WINDOWS) && \
     (__has_include(<winrt/Windows.Devices.Geolocation.h>) || __has_include(<locationapi.h>))) || \
    (defined(XOS_LOCATION_HARMONY) && __has_include(<LocationKit/oh_location.h>))
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::PARTIALLY_SUPPORTED;
#endif
}

}  // namespace XOS::Location
