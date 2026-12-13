/**
 * @file dns-client.h
 * @brief Shared A, AAAA and PTR resolver with UDP and truncated-response TCP fallback.
 */

#ifndef MINIOS_USER_DNS_CLIENT_H
#define MINIOS_USER_DNS_CLIENT_H
#include "user/dns-wire.h"

namespace XOS::MiniOS::User {

constexpr unsigned kServers = 2;
constexpr uint16_t kDnsPort = 53;
uint32_t           ParseIpv4(const char* text) noexcept;
void               ReadResolvers(uint32_t (&servers)[kServers]) noexcept;
DnsResult          ResolveDns(
    const char* host,
    const uint32_t (&servers)[kServers],
    uint16_t    port,
    DnsAnswers& answers) noexcept;
}  // namespace XOS::MiniOS::User

#endif
