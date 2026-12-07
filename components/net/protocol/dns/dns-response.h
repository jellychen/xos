/**
 * @file dns-response.h
 * @brief DNS response status and decoded answer records.
 */

#ifndef NXR_NET_PROTOCOL_DNS_DNS_RESPONSE_H
#define NXR_NET_PROTOCOL_DNS_DNS_RESPONSE_H

#include "dns-record.h"

#include <cstdint>
#include <vector>

namespace Net {

/**
 * @brief Owns the protocol result of a successful HTTP DNS exchange.
 */
struct DnsResponse {
    /**
     * @brief DNS response code. Zero means NOERROR and 3 means NXDOMAIN.
     */
    std::uint16_t response_code_ = 0;

    /**
     * @brief Supported IN records in the DNS answer section.
     */
    std::vector<DnsRecord> answers_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_DNS_DNS_RESPONSE_H
