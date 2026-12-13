/**
 * @file inet.h
 * @brief Conversion between text and binary IP addresses.
 */

#ifndef MINIOS_USER_ARPA_INET_H
#define MINIOS_USER_ARPA_INET_H
#include "user/include/netinet/in.h"

/**
 * @brief Parses a legacy IPv4 literal with one to four components.
 * @param text Decimal, octal or hexadecimal components.
 * @return Network-order address or INADDR_NONE for invalid input.
 */
MINIOS_POSIX_EXTERN in_addr_t inet_addr(const char* text) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Formats an IPv4 address in dotted decimal.
 * @param address Network-order IPv4 address.
 * @return Borrowed static storage replaced by the next call.
 */
MINIOS_POSIX_EXTERN char* inet_ntoa(struct in_addr address) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Formats an Internet address without modifying short output buffers.
 * @param family AF_INET or AF_INET6.
 * @param address Four or sixteen network-order bytes.
 * @param text Caller-owned output buffer.
 * @param size Buffer capacity including the terminator.
 * @return The output buffer on success or null with errno set.
 */
MINIOS_POSIX_EXTERN const char*
inet_ntop(int family, const void* address, char* text, socklen_t size) MINIOS_POSIX_NOEXCEPT;

/**
 * @brief Parses a strict IPv4 or IPv6 literal.
 * @param family AF_INET or AF_INET6.
 * @param text NUL-terminated literal without a zone suffix.
 * @param address Destination for four or sixteen network-order bytes.
 * @return One on success, zero for malformed text or minus one for an unsupported family.
 */
MINIOS_POSIX_EXTERN int inet_pton(int family, const char* text, void* address)
    MINIOS_POSIX_NOEXCEPT;
#endif
