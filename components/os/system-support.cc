/**
 * @file system-support.cc
 * @brief Reports the OS operations capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::OS {

/**
 * @brief Report the current system and build's OS operations support.
 * @details Native process and descriptor operations distinguish desktop and fallback backends.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(NXR_OS_HAS_WINDOWS_CRT) || defined(NXR_OS_HAS_POSIX_PROCESS)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::PARTIALLY_SUPPORTED;
#endif
}

}  // namespace XOS::OS
