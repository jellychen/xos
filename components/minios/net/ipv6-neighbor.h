/**
 * @file ipv6-neighbor.h
 * @brief Cache entry for single-link IPv6 neighbor discovery.
 */

#ifndef MINIOS_NET_IPV6_NEIGHBOR_H
#define MINIOS_NET_IPV6_NEIGHBOR_H

#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Associates a host suffix with its Ethernet destination until expiration.
 */
struct Ipv6Neighbor {
    /**
     * @brief Host suffix within the directly connected prefix.
     */
    uint32_t host_;

    /**
     * @brief Destination link-layer address in wire order.
     */
    uint8_t mac_[6];

    /**
     * @brief Absolute counter tick after which discovery must run again.
     */
    uint64_t expires_;
};

}  // namespace XOS::MiniOS::Detail

#endif  // MINIOS_NET_IPV6_NEIGHBOR_H
