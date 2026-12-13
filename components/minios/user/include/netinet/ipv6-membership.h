/**
 * @file ipv6-membership.h
 * @brief IPv6 multicast membership request layout.
 */

#ifndef MINIOS_USER_NETINET_IPV6_MEMBERSHIP_H
#define MINIOS_USER_NETINET_IPV6_MEMBERSHIP_H

#include "user/include/netinet/ipv6-address.h"

/**
 * @brief Describes a multicast group on a selected interface.
 */
struct ipv6_mreq {
    /**
     * @brief IPv6 multicast group address.
     */
    struct in6_addr ipv6mr_multiaddr;

    /**
     * @brief Local interface index.
     */
    unsigned ipv6mr_interface;
};

#endif
