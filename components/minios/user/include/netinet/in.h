/**
 * @file in.h
 * @brief POSIX IPv4 address layout and network-byte-order functions.
 */

#ifndef MINIOS_USER_NETINET_IN_H
#define MINIOS_USER_NETINET_IN_H

#include "user/include/netinet/ipv6-socket.h"
#include "user/include/netinet/ipv6-membership.h"
#include "user/include/netinet/ipv6-address.h"
#include "user/include/features.h"

#include <stdint.h>

#include "user/include/netinet/ip-address.h"
#include "user/include/sys/socket.h"

#define INET_ADDRSTRLEN 16
#define INET6_ADDRSTRLEN 46
#define IPPROTO_IP 0
#define IPPROTO_ICMP 1
#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define IPPROTO_IPV6 41
#define IPPROTO_ICMPV6 58
#define INADDR_NONE UINT32_MAX
#define INADDR_ANY 0u
#define INADDR_LOOPBACK 0x7f000001u

/**
 * @brief POSIX IPv4 socket address layout.
 */
struct sockaddr_in {
    /**
     * @brief AF_INET in host order.
     */
    sa_family_t sin_family;

    /**
     * @brief Network-order port.
     */
    in_port_t sin_port;

    /**
     * @brief Network-order IPv4 address.
     */
    struct in_addr sin_addr;

    /**
     * @brief Padding for the generic sockaddr.
     */
    unsigned char sin_zero[8];
} __attribute__((__may_alias__));

MINIOS_POSIX_STATIC_ASSERT(
    sizeof(struct sockaddr_in) == sizeof(struct sockaddr),
    "IPv4 socket address layout");

/**
 * @brief Converts a 16-bit word from host to network byte order.
 * @param value Word in host order.
 * @return Word in network order.
 */
MINIOS_POSIX_EXTERN uint16_t htons(uint16_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 32-bit word from host to network byte order.
 * @param value Word in host order.
 * @return Word in network order.
 */
MINIOS_POSIX_EXTERN uint32_t htonl(uint32_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 16-bit word from network to host byte order.
 * @param value Word in network order.
 * @return Word in host order.
 */
MINIOS_POSIX_EXTERN uint16_t ntohs(uint16_t value) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Converts a 32-bit word from network to host byte order.
 * @param value Word in network order.
 * @return Word in host order.
 */
MINIOS_POSIX_EXTERN uint32_t ntohl(uint32_t value) MINIOS_POSIX_NOEXCEPT;

#endif
