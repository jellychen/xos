/**
 * @file service-entry.h
 * @brief Service database record with a port in network byte order.
 */

#ifndef MINIOS_USER_SERVICE_ENTRY_H
#define MINIOS_USER_SERVICE_ENTRY_H

struct servent {
    /**
     * @brief Canonical service name.
     */
    char* s_name;

    /**
     * @brief Null-terminated list of alternative names.
     */
    char** s_aliases;

    /**
     * @brief Service port in network byte order.
     */
    int s_port;

    /**
     * @brief Transport protocol associated with this service.
     */
    char* s_proto;
};

#endif
