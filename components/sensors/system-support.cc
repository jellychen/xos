/**
 * @file system-support.cc
 * @brief Maps selected native providers to the common support levels.
 */

#include "system-support.h"

#if defined(XOS_SENSORS_WEB)
#include "backend/platform.h"
#endif

namespace XOS::Sensors {

/**
 * @brief Checks backend and runtime availability without requesting sensor access.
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
#elif defined(XOS_SENSORS_WEB)
    return Detail::HasWebSensors() ? SystemSupport::PARTIALLY_SUPPORTED
                                   : SystemSupport::UNSUPPORTED;
#elif defined(XOS_SENSORS_PARTIAL)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::Sensors
