/**
 * @file endpoint-options.h
 * @brief Configures a UDP endpoint and its accepted application protocols.
 */

#ifndef XOS_NET_P2P_ENDPOINT_OPTIONS_H
#define XOS_NET_P2P_ENDPOINT_OPTIONS_H

#include <cstdint>
#include <string>
#include <vector>

namespace XOS::NetP2p {

/**
 * @brief Supplies the local UDP address and the inbound ALPN preference order.
 */
struct EndpointOptions {
    /**
     * @brief Numeric IPv4 or unscoped IPv6 address without brackets.
     */
    std::string bind_ip_ = "0.0.0.0";

    /**
     * @brief Local UDP port, or zero to let the system allocate one.
     */
    std::uint16_t bind_port_ = 0;

    /**
     * @brief Accepted ALPN byte strings, most preferred first.
     * @details An empty list disables inbound connections.
     */
    std::vector<std::string> protocols_;
};

}  // namespace XOS::NetP2p

#endif
