/**
 * @file system-support.cc
 * @brief Reports availability of the built-in memberlist network backend.
 */

#include "system-support.h"

namespace XOS::Memberlist {

/**
 * @brief Reports whether this build provides its own native network transport.
 * @return The available support level without probing permissions or open ports.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_MEMBERLIST_NATIVE)
    return XOS::SystemSupport::SUPPORTED;
#else
    return XOS::SystemSupport::PARTIALLY_SUPPORTED;
#endif
}

}  // namespace XOS::Memberlist
