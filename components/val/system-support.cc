/**
 * @file system-support.cc
 * @brief Reports the packed value capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::Val {

/**
 * @brief Report the current system and build's packed value support.
 * @details The value and codec implementations are portable across the configured targets.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return SystemSupport::SUPPORTED;
}

}  // namespace XOS::Val
