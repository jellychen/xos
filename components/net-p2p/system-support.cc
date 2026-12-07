/**
 * @file system-support.cc
 * @brief Reports the peer-to-peer networking capabilities available on the current system.
 */

#include "system-support.h"
#include "backend-config.h"

namespace XOS::NetP2p {

/**
 * @brief Report the current system and build's peer-to-peer networking support.
 * @details The transport requires both the configured native backend and QUIC support in OpenSSL.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
#if defined(XOS_NET_P2P_HAS_QUIC)
    return SystemSupport::SUPPORTED;
#else
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::NetP2p
