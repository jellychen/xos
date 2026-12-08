/**
 * @file system-support.cc
 * @brief Reports the LAN discovery capabilities available on the current system.
 */

#include "system-support.h"

#if defined(XOS_LANHELLO_NATIVE)
#include "interface.h"
#endif

namespace XOS::LanHello {

/**
 * @brief Report the current system and build's LAN discovery support.
 * @details Discovery needs a native backend and an interface enumeration API at runtime.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_LANHELLO_NATIVE)
    return Detail::HasInterfaceEnumeration() ? SystemSupport::SUPPORTED
                                             : SystemSupport::UNSUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::LanHello
