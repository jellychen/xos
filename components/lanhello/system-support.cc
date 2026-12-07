/**
 * @file system-support.cc
 * @brief Reports the LAN discovery capabilities available on the current system.
 */

#include "system-support.h"

namespace XOS::LanHello {

/**
 * @brief Report the current system and build's LAN discovery support.
 * @details Discovery requires the compiled native multicast backend.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_LANHELLO_NATIVE)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::LanHello
