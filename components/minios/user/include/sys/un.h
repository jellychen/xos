/**
 * @file un.h
 * @brief Local socket address layout shared by all native user programs.
 */

#ifndef MINIOS_USER_SYS_UN_H
#define MINIOS_USER_SYS_UN_H

#include "user/include/sys/socket.h"

/**
 * @brief Address record whose family alone is returned for unnamed socket pairs.
 */
struct sockaddr_un {
    /**
     * @brief Local address family, AF_UNIX.
     */
    sa_family_t sun_family;

    /**
     * @brief Filesystem pathname. Unnamed sockets have no pathname bytes.
     */
    char sun_path[108];
} __attribute__((__may_alias__));

#endif
