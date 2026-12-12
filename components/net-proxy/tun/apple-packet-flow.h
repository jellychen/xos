/**
 * @file apple-packet-flow.h
 * @brief Wraps the virtual interface provided to an Apple Packet Tunnel extension.
 */

#ifndef XOS_NET_PROXY_APPLE_PACKET_FLOW_H
#define XOS_NET_PROXY_APPLE_PACKET_FLOW_H

#include "virtual-network.h"

#if defined(__OBJC__) && defined(__APPLE__)
#import <TargetConditionals.h>

#if TARGET_OS_WATCH
namespace XOS::NetProxy {

/**
 * @brief Reject Apple packet flows on watchOS without importing NetworkExtension.
 * @param flow Unused host object. The packet tunnel class is unavailable on watchOS.
 * @param name Unused display name.
 * @return An operation_not_supported error without retaining the object.
 */
[[nodiscard]] inline Result<VirtualNetwork> AdoptApplePacketFlow(
    id               flow,
    std::string_view name = "packet-tunnel") {
    static_cast<void>(flow);
    static_cast<void>(name);
    return Result<VirtualNetwork>::Failure(
        std::make_error_code(std::errc::operation_not_supported));
}

}  // namespace XOS::NetProxy
#else

@class NEPacketTunnelFlow;

namespace XOS::NetProxy {

/**
 * @brief Adopt a configured extension's packet flow and enable traffic accounting.
 * @param flow Non-null flow provided by the extension, retained during use.
 * @param name Display name copied by the device.
 * @return Owned virtual network, invalid_argument for a null flow, or operation_not_supported on
 * older systems.
 * @throws std::bad_alloc If the device or its counters cannot be allocated.
 * @details Use an I/O worker outside the provider's callback queue. Set tunnel network settings
 *          before calling this function and stop I/O before closing the extension. A read that
 *          reaches its deadline leaves the outstanding system read available for the next call.
 */
[[nodiscard]] Result<VirtualNetwork> AdoptApplePacketFlow(
    NEPacketTunnelFlow* flow,
    std::string_view    name = "packet-tunnel");

}  // namespace XOS::NetProxy

#endif
#endif
#endif  // XOS_NET_PROXY_APPLE_PACKET_FLOW_H
