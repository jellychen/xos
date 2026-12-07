/**
 * @file network-backend.h
 * @brief Selects the native virtual interface and descriptor implementations.
 */

#ifndef XOS_NET_PROXY_NETWORK_BACKEND_H
#define XOS_NET_PROXY_NETWORK_BACKEND_H

#include "network-options.h"
#include "packet-device.h"

#include <memory>

namespace XOS::NetProxy::Detail {

/**
 * @brief Check whether a native backend for opening interfaces is compiled in.
 * @return True when a native implementation is present.
 */
[[nodiscard]] bool SupportsVirtualNetwork() noexcept;

/**
 * @brief Open a native virtual interface.
 * @param options Validated common configuration, borrowed for this call.
 * @return Owned packet device or a platform error.
 * @throws std::bad_alloc If bookkeeping cannot be allocated.
 */
[[nodiscard]] Result<std::unique_ptr<PacketDevice>> OpenVirtualNetwork(
    const NetworkOptions& options);

/**
 * @brief Wrap a descriptor from an authorized operating-system host.
 * @param descriptor Owned unframed TUN descriptor.
 * @param name Descriptive name copied into the device.
 * @return Owned device or a platform error.
 * @throws std::bad_alloc If bookkeeping cannot be allocated.
 */
[[nodiscard]] Result<std::unique_ptr<PacketDevice>> AdoptVirtualNetworkDescriptor(
    int              descriptor,
    std::string_view name);

}  // namespace XOS::NetProxy::Detail

#endif  // XOS_NET_PROXY_NETWORK_BACKEND_H
