/**
 * @file in.h
 * @brief POSIX IPv4 address layout and network-byte-order functions.
 */

#ifndef MINIOS_USER_NETINET_IN_H
#define MINIOS_USER_NETINET_IN_H

#include "user/include/features.h"

#include <stdint.h>

#include "user/include/netinet/ip-address.h"
#include "user/include/sys/socket.h"

#define IPPROTO_TCP 6
#define IPPROTO_UDP 17
#define INADDR_ANY 0u
#define INADDR_LOOPBACK 0x7f000001u

typedef uint16_t in_port_t;

/** @brief IPv6 address bytes in network order. */
struct in6_addr {
    uint8_t s6_addr[16];
};

#define IN6ADDR_ANY_INIT {{0}}
#define IN6ADDR_LOOPBACK_INIT {{0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1}}

static const struct in6_addr in6addr_any = IN6ADDR_ANY_INIT;
static const struct in6_addr in6addr_loopback = IN6ADDR_LOOPBACK_INIT;

/** @brief IPv6 socket address with a network-order port and host-order scope identifier. */
struct sockaddr_in6 {
    sa_family_t sin6_family;
    in_port_t sin6_port;
    uint32_t sin6_flowinfo;
    struct in6_addr sin6_addr;
    uint32_t sin6_scope_id;
};
MINIOS_POSIX_STATIC_ASSERT(sizeof(struct sockaddr_in6) == 28, "IPv6 socket address layout");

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
};

MINIOS_POSIX_STATIC_ASSERT(
    sizeof(struct sockaddr_in) == sizeof(struct sockaddr),
    "IPv4 socket address layout");

/**
 * @brief Converts a host short to network order.
 * @param value Host-order word.
 * @return Network-order word.
 */
static inline uint16_t htons(uint16_t value) MINIOS_POSIX_NOEXCEPT {
    return __builtin_bswap16(value);
}

/**
 * @brief Converts a host long to network order.
 * @param value Host-order word.
 * @return Network-order word.
 */
static inline uint32_t htonl(uint32_t value) MINIOS_POSIX_NOEXCEPT {
    return __builtin_bswap32(value);
}

/**
 * @brief Converts a network short to host order.
 * @param value Network-order word.
 * @return Host-order word.
 */
static inline uint16_t ntohs(uint16_t value) MINIOS_POSIX_NOEXCEPT {
    return htons(value);
}

/**
 * @brief Converts a network long to host order.
 * @param value Network-order word.
 * @return Host-order word.
 */
static inline uint32_t ntohl(uint32_t value) MINIOS_POSIX_NOEXCEPT {
    return htonl(value);
}

#endif
