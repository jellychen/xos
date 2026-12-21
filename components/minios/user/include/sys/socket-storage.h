/**
 * @file socket-storage.h
 * @brief Generic socket address storage for local, IPv4 and IPv6 endpoints.
 */

#ifndef MINIOS_USER_SYS_SOCKET_STORAGE_H
#define MINIOS_USER_SYS_SOCKET_STORAGE_H

typedef unsigned short sa_family_t;

/**
 * @brief Aligned storage that permits access through a protocol-specific address pointer.
 */
struct sockaddr_storage {
    /**
     * @brief Address family at the same offset as sockaddr::sa_family.
     */
    sa_family_t ss_family;

    /**
     * @brief Space for the remaining bytes of any supported socket address.
     */
    unsigned char ss_data[128 - sizeof(sa_family_t)];
} __attribute__((__aligned__(8), __may_alias__));

#endif
