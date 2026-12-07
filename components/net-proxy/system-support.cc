/**
 * @file system-support.cc
 * @brief Reports the system proxy and virtual network capabilities available on the current system.
 */

#include "system-support.h"

#include "proxy/system-proxy.h"
#include "tun/virtual-network.h"

namespace XOS::NetProxy {

/**
 * @brief Report the current system and build's system proxy and virtual network support.
 * @details Host-provided descriptors can be used on targets without direct TUN creation.
 * @return The component's system support level.
 */
XOS::SystemSupport IsCurrentSystemSupported() noexcept {
    const bool proxy   = SystemProxy::IsSupported();
    const bool network = VirtualNetwork::IsSupported();
    if (proxy && network) {
        return SystemSupport::SUPPORTED;
    }
#if defined(XOS_NET_PROXY_HOST_DEVICE)
    return SystemSupport::PARTIALLY_SUPPORTED;
#else
    if (proxy || network) {
        return SystemSupport::PARTIALLY_SUPPORTED;
    }
    return SystemSupport::UNSUPPORTED;
#endif
}

}  // namespace XOS::NetProxy
