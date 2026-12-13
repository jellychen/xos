/**
 * @file ipv6-address.h
 * @brief IPv6 address representation and well-known initializers.
 */

#ifndef MINIOS_USER_NETINET_IPV6_ADDRESS_H
#define MINIOS_USER_NETINET_IPV6_ADDRESS_H

#include "user/include/features.h"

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

/**
 * @brief Process-wide wildcard address.
 */
MINIOS_POSIX_EXTERN const struct in6_addr in6addr_any;

/**
 * @brief Process-wide loopback address.
 */
MINIOS_POSIX_EXTERN const struct in6_addr in6addr_loopback;

/**
 * @brief Tests a zero prefix without unaligned loads or host-order assumptions.
 * @param address Network-order address.
 * @param length Number of initial octets to check, at most sixteen.
 * @return One when every selected octet is zero, otherwise zero.
 */
static inline int MiniOSZeroPrefix(const struct in6_addr* address, unsigned length)
    MINIOS_POSIX_NOEXCEPT {
    for (unsigned i = 0; i < length; ++i) {
        if (address->s6_addr[i]) {
            return 0;
        }
    }
    return 1;
}

/**
 * @brief Compares the scope nibble while ignoring multicast flags.
 * @param address Network-order address.
 * @param scope Required multicast scope.
 * @return One on a multicast match, otherwise zero.
 */
static inline int MiniOSMulticastScope(const struct in6_addr* address, unsigned scope)
    MINIOS_POSIX_NOEXCEPT {
    return address->s6_addr[0] == 0xff && (address->s6_addr[1] & 15u) == scope;
}

/**
 * @brief Recognizes the unspecified address.
 * @param address Network-order address.
 * @return One on a match, otherwise zero.
 */
static inline int MiniOSIsUnspecified(const struct in6_addr* address) MINIOS_POSIX_NOEXCEPT {
    return MiniOSZeroPrefix(address, 16);
}

#define IN6_IS_ADDR_UNSPECIFIED(address) MiniOSIsUnspecified((address))

/**
 * @brief Recognizes the loopback address.
 * @param address Network-order address.
 * @return One on a match, otherwise zero.
 */
static inline int MiniOSIsLoopback(const struct in6_addr* address) MINIOS_POSIX_NOEXCEPT {
    return address->s6_addr[15] == 1 && MiniOSZeroPrefix(address, 15);
}

#define IN6_IS_ADDR_LOOPBACK(address) MiniOSIsLoopback((address))

/**
 * @brief Recognizes the multicast prefix.
 * @param address Network-order address.
 * @return One on a match, otherwise zero.
 */
static inline int MiniOSIsMulticast(const struct in6_addr* address) MINIOS_POSIX_NOEXCEPT {
    return address->s6_addr[0] == 0xff;
}

#define IN6_IS_ADDR_MULTICAST(address) MiniOSIsMulticast((address))

/**
 * @brief Recognizes the link-local unicast prefix.
 * @param address Network-order address.
 * @return One on a match, otherwise zero.
 */
static inline int MiniOSIsLinkLocal(const struct in6_addr* address) MINIOS_POSIX_NOEXCEPT {
    return address->s6_addr[0] == 0xfe && (address->s6_addr[1] & 0xc0) == 0x80;
}

#define IN6_IS_ADDR_LINKLOCAL(address) MiniOSIsLinkLocal((address))

/**
 * @brief Recognizes the site-local unicast prefix.
 * @param address Network-order address.
 * @return One on a match, otherwise zero.
 */
static inline int MiniOSIsSiteLocal(const struct in6_addr* address) MINIOS_POSIX_NOEXCEPT {
    return address->s6_addr[0] == 0xfe && (address->s6_addr[1] & 0xc0) == 0xc0;
}

#define IN6_IS_ADDR_SITELOCAL(address) MiniOSIsSiteLocal((address))

/**
 * @brief Recognizes an IPv4-mapped address.
 * @param address Network-order address.
 * @return One on a match, otherwise zero.
 */
static inline int MiniOSIsMapped(const struct in6_addr* address) MINIOS_POSIX_NOEXCEPT {
    return address->s6_addr[10] == 0xff && address->s6_addr[11] == 0xff &&
           MiniOSZeroPrefix(address, 10);
}

#define IN6_IS_ADDR_V4MAPPED(address) MiniOSIsMapped((address))

/**
 * @brief Recognizes an IPv4-compatible address excluding wildcard and loopback.
 * @param address Network-order address.
 * @return One on a match, otherwise zero.
 */
static inline int MiniOSIsCompatible(const struct in6_addr* address) MINIOS_POSIX_NOEXCEPT {
    return MiniOSZeroPrefix(address, 12) && (address->s6_addr[12] || address->s6_addr[13] ||
                                             address->s6_addr[14] || address->s6_addr[15] > 1);
}

#define IN6_IS_ADDR_V4COMPAT(address) MiniOSIsCompatible((address))

#define IN6_IS_ADDR_MC_NODELOCAL(address) MiniOSMulticastScope((address), 1)
#define IN6_IS_ADDR_MC_LINKLOCAL(address) MiniOSMulticastScope((address), 2)
#define IN6_IS_ADDR_MC_SITELOCAL(address) MiniOSMulticastScope((address), 5)
#define IN6_IS_ADDR_MC_ORGLOCAL(address) MiniOSMulticastScope((address), 8)
#define IN6_IS_ADDR_MC_GLOBAL(address) MiniOSMulticastScope((address), 14)

#endif  // MINIOS_USER_NETINET_IPV6_ADDRESS_H
