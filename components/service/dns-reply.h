/**
 * @file dns-reply.h
 * @brief Describes the result returned by a DNS handler.
 */

#ifndef XOS_SERVICE_DNS_REPLY_H
#define XOS_SERVICE_DNS_REPLY_H

#include "dns-answer.h"

#include <array>
#include <vector>

namespace XOS::Service {

/**
 * @brief An owned DNS response with optional answer records.
 */
struct DnsReply {
    std::vector<DnsAnswer> answers_;      ///< Records belonging to the queried name.
    std::uint8_t           code_ = 0;     ///< DNS RCODE between 0 and 15. Use 3 for NXDOMAIN.
    bool authoritative_          = true;  ///< Sets AA when the handler serves authoritative data.

    /**
     * @brief Append an A record.
     * @param address Four IPv4 address octets in presentation order.
     * @param ttl Time to live in seconds.
     */
    void AddA(const std::array<std::uint8_t, 4>& address, std::uint32_t ttl = 60);

    /**
     * @brief Append an AAAA record.
     * @param address Sixteen IPv6 address octets in network order.
     * @param ttl Time to live in seconds.
     */
    void AddAaaa(const std::array<std::uint8_t, 16>& address, std::uint32_t ttl = 60);
};

}  // namespace XOS::Service

#endif  // XOS_SERVICE_DNS_REPLY_H
