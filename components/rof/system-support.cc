/**
 * @file system-support.cc
 * @brief Reports the read-only archive capabilities available on the current system.
 */

#include "system-support.h"

#ifndef XOS_ROF_UNSUPPORTED
#include "common/files/posix-support.h"
#endif

namespace XOS::Rof {

/**
 * @brief Report the current system and build's read-only archive support.
 * @details The build selects the same backend for the query and every archive operation.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_ROF_UNSUPPORTED) || (!defined(_WIN32) && !defined(COMMON_HAS_POSIX_FILES))
    return SystemSupport::UNSUPPORTED;
#elif !defined(_WIN32) && !defined(COMMON_HAS_POSIX_DIRECTORY)
    /*
     * Archive indexes are independent of the native directory cursor needed for packing.
     */
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    return SystemSupport::SUPPORTED;
#endif
}

}  // namespace XOS::Rof
