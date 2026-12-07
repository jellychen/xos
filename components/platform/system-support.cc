/**
 * @file system-support.cc
 * @brief Reports the platform services capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Platform {

/**
 * @brief Report the current system and build's platform services support.
 * @details Desktop features such as global input, file watching and the tray are platform
 * dependent.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(NXR_PLATFORM_HAS_GLOBAL_INPUT) && defined(NXR_PLATFORM_HAS_FILE_WATCH) && \
    defined(NXR_PLATFORM_HAS_SYSTEM_TRAY)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::PARTIALLY_SUPPORTED;
#endif
}

}  // namespace XOS::Platform
