/**
 * @file system-support.cc
 * @brief Reports the packed value capabilities available on the current system.
 */

#include "system-support.h"

#include "wire-format.h"

namespace XOS::Val {

/**
 * @brief Report the current system and build's packed value support.
 * @details The portable implementation depends on the target ABI and floating-point mode.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    return Detail::kWireSupported ? SystemSupport::SUPPORTED : SystemSupport::UNSUPPORTED;
}

}  // namespace XOS::Val
