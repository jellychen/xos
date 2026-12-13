/**
 * @file network-service.h
 * @brief Built-in port names shared by forward and reverse lookups.
 */

#ifndef MINIOS_USER_NETWORK_SERVICE_H
#define MINIOS_USER_NETWORK_SERVICE_H

#include "user/include/sys/socket.h"

namespace XOS::MiniOS::User {

struct Service {
    /**
     * @brief Service port in host byte order.
     */
    unsigned port_;

    /**
     * @brief Socket type restricting the service transport.
     */
    int type_;

    /**
     * @brief Canonical name matched by service lookup.
     */
    const char* name_;
};

inline constexpr Service kServices[] = {
    { 53,           0, "domain"},
    { 80, SOCK_STREAM,   "http"},
    {443, SOCK_STREAM,  "https"},
    { 22, SOCK_STREAM,    "ssh"},
    {123,  SOCK_DGRAM,    "ntp"}
};
}  // namespace XOS::MiniOS::User

#endif
