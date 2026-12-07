/**
 * @file dhcp-lease.h
 * @brief DHCPv4 offer or acknowledged lease parameters.
 */

#ifndef NXR_NET_PROTOCOL_DHCP_DHCP_LEASE_H
#define NXR_NET_PROTOCOL_DHCP_DHCP_LEASE_H

#include <cstdint>
#include <string>
#include <vector>

namespace Net {

/**
 * @brief Owns DHCPv4 server response parameters for the caller.
 */
struct DhcpLease {
    /**
     * @brief Offered or acknowledged IPv4 address, server and subnet mask.
     */
    std::string address_, server_, subnet_mask_;

    /**
     * @brief Advertised routers and DNS servers in server preference order.
     */
    std::vector<std::string> routers_, dns_servers_;

    /**
     * @brief Lease duration in seconds, or zero if the server omitted it.
     */
    std::uint32_t lifetime_seconds_ = 0;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_DHCP_DHCP_LEASE_H
