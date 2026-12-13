/**
 * @file ipv6-address.h
 * @brief IPv6 address representation and well-known initializers.
 */

#ifndef MINIOS_USER_NETINET_IPV6_ADDRESS_H
#define MINIOS_USER_NETINET_IPV6_ADDRESS_H

#include <stdint.h>

/**
 * @brief IPv6 address bytes in network order.
 */
struct in6_addr {
    /**
     * @brief Sixteen IPv6 address octets in network order.
     */
    uint8_t s6_addr[16];
};

#define IN6ADDR_ANY_INIT {{0}}
#define IN6ADDR_LOOPBACK_INIT \
    {                         \
        {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1} \
}

static const struct in6_addr in6addr_any      = IN6ADDR_ANY_INIT;
static const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;

#endif  // MINIOS_USER_NETINET_IPV6_ADDRESS_H
