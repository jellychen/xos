/**
 * @file inet.h
 * @brief Conversion between text and binary IP addresses.
 */

#ifndef MINIOS_USER_ARPA_INET_H
#define MINIOS_USER_ARPA_INET_H
#include "user/include/netinet/in.h"

MINIOS_POSIX_EXTERN const char*
inet_ntop(int family, const void* address, char* text, socklen_t size) MINIOS_POSIX_NOEXCEPT;
MINIOS_POSIX_EXTERN int inet_pton(int family, const char* text, void* address)
    MINIOS_POSIX_NOEXCEPT;
#endif
