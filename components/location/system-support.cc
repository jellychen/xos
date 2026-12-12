/**
 * @file system-support.cc
 * @brief Reports support for the default system source, independent of custom providers.
 */

#include "system-support.h"

#include "backend/backend.h"

namespace XOS::Location {

/**
 * @brief Check the selected backend without contacting a system service.
 * @return Maximum support provided by the linked implementation.
 */
SystemSupport Detail::GetBackendSupport() noexcept {
#if defined(XOS_LOCATION_NATIVE) || defined(XOS_LOCATION_GEOCLUE) || \
    (defined(XOS_LOCATION_WINDOWS) &&                                \
     (__has_include(<winrt/Windows.Devices.Geolocation.h>) || __has_include(<locationapi.h>)))
    return SystemSupport::SUPPORTED;
#elif defined(XOS_LOCATION_HARMONY)
    return HasLocationKit() ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
#elif defined(__EMSCRIPTEN__)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

/**
 * @brief Check for a system positioning implementation without requesting a fix.
 * @return Runtime support, independent of the caller's permission or the location switch.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_LOCATION_WINDOWS) || defined(XOS_LOCATION_HARMONY) || \
    defined(XOS_LOCATION_GEOCLUE) || defined(__EMSCRIPTEN__)
    /*
     * These APIs can be absent on the host even when the SDK exposes them.
     */
    return GetLocationStatus().support_;
#else
    return Detail::GetBackendSupport();
#endif
}

}  // namespace XOS::Location
