/**
 * @file ip-address.h
 * @brief Network-order POSIX IPv4 address.
 */

#ifndef MINIOS_USER_NETINET_IP_ADDRESS_H
#define MINIOS_USER_NETINET_IP_ADDRESS_H

#include <stdint.h>

typedef uint32_t in_addr_t;

/**
 * @brief IPv4 address stored in network order.
 */
struct in_addr {
    /**
     * @brief Network-order IPv4 address.
     */
    in_addr_t s_addr;
};

#endif
