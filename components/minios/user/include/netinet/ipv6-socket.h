/**
 * @file ipv6-socket.h
 * @brief Network port type and IPv6 socket address representation.
 */

#ifndef MINIOS_USER_NETINET_IPV6_SOCKET_H
#define MINIOS_USER_NETINET_IPV6_SOCKET_H

#include "user/include/netinet/ipv6-address.h"
#include "user/include/sys/socket.h"

#include <stdint.h>

typedef uint16_t in_port_t;

/**
 * @brief IPv6 socket address with a network-order port and host-order scope identifier.
 */
struct sockaddr_in6 {
    /**
     * @brief Family identifying an IPv6 endpoint.
     */
    sa_family_t sin6_family;

    /**
     * @brief Transport port in network byte order.
     */
    in_port_t sin6_port;

    /**
     * @brief Traffic class and flow label information.
     */
    uint32_t sin6_flowinfo;

    /**
     * @brief IPv6 interface address in network order.
     */
    struct in6_addr sin6_addr;

    /**
     * @brief Interface scope identifier for scoped addresses.
     */
    uint32_t sin6_scope_id;
} __attribute__((__may_alias__));

MINIOS_POSIX_STATIC_ASSERT(sizeof(struct sockaddr_in6) == 28, "IPv6 socket address layout");

#endif  // MINIOS_USER_NETINET_IPV6_SOCKET_H
