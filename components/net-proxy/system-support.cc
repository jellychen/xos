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
    /* Direct creation and descriptor adoption are independent capabilities. */
    const bool proxy   = SystemProxy::IsSupported();
    const bool network = VirtualNetwork::IsSupported();
    if (proxy && network) {
        return SystemSupport::SUPPORTED;
    }
    if (proxy || network || VirtualNetwork::SupportsDescriptor()) {
        return SystemSupport::PARTIALLY_SUPPORTED;
    }
    return SystemSupport::UNSUPPORTED;
}

}  // namespace XOS::NetProxy
