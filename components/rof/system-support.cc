/**
 * @file system-support.cc
 * @brief Reports the read-only archive capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Rof {

/**
 * @brief Report the current system and build's read-only archive support.
 * @details The linked archive implementation uses the portable compression and file APIs.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return SystemSupport::SUPPORTED;
}

}  // namespace XOS::Rof
