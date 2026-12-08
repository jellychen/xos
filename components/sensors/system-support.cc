/**
 * @file system-support.cc
 * @brief Maps selected native providers to the common support levels.
 */

#include "system-support.h"

namespace XOS::Sensors {

/**
 * @brief Reports build-time coverage without making a platform service call.
 * @return Supported for the main native providers, partial for limited providers, or unsupported.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_SENSORS_NATIVE)
    return SystemSupport::SUPPORTED;
#elif defined(XOS_SENSORS_MACOS)
    if (__builtin_available(macOS 14.0, *)) {
        return SystemSupport::PARTIALLY_SUPPORTED;
    }
    return SystemSupport::UNSUPPORTED;
#elif defined(XOS_SENSORS_PARTIAL)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Sensors
