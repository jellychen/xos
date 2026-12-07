/**
 * @file dns-reply.cc
 * @brief Constructs common DNS answer records from numeric address octets.
 */

#include "../../service.h"

namespace XOS::Service {

/**
 * @brief Append an IPv4 resource record in wire order.
 * @param address IPv4 octets.
 * @param ttl Cache lifetime in seconds.
 */
void DnsReply::AddA(const std::array<std::uint8_t, 4>& address, std::uint32_t ttl) {
    answers_.push_back({
        1, ttl, {reinterpret_cast<const char*>(address.data()), address.size()}
    });
}

/**
 * @brief Append an IPv6 resource record in wire order.
 * @param address IPv6 octets.
 * @param ttl Cache lifetime in seconds.
 */
void DnsReply::AddAaaa(const std::array<std::uint8_t, 16>& address, std::uint32_t ttl) {
    answers_.push_back({
        28, ttl, {reinterpret_cast<const char*>(address.data()), address.size()}
    });
}

}  // namespace XOS::Service
