/**
 * @file protocol-entry.h
 * @brief Protocol database record with a host-order protocol number.
 */

#ifndef MINIOS_USER_PROTOCOL_ENTRY_H
#define MINIOS_USER_PROTOCOL_ENTRY_H

struct protoent {
    /**
     * @brief Canonical protocol name.
     */
    char* p_name;

    /**
     * @brief Null-terminated list of alternative names.
     */
    char** p_aliases;

    /**
     * @brief Protocol number used for socket creation.
     */
    int p_proto;
};

#endif
