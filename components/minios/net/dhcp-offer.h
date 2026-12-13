/**
 * @file dhcp-offer.h
 * @brief Configuration and lease times decoded from a DHCP server response.
 */

#ifndef MINIOS_NET_DHCP_OFFER_H
#define MINIOS_NET_DHCP_OFFER_H

#include "net/ipv4-config.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Wire values used to validate and install a DHCP response.
 */
struct DhcpOffer {
    /**
     * @brief Address, subnet and routes supplied by the server.
     */
    Ipv4Config config_;

    /**
     * @brief Server identifier.
     */
    uint32_t server_;

    /**
     * @brief Lifetime in seconds, or UINT32_MAX for an infinite lease.
     */
    uint32_t lifetime_;

    /**
     * @brief Optional renewal delay in seconds.
     */
    uint32_t renewal_;

    /**
     * @brief Optional rebinding delay in seconds.
     */
    uint32_t rebind_;

    /**
     * @brief DHCP message type.
     */
    uint8_t type_;
};

}  // namespace XOS::MiniOS::Detail

#endif
