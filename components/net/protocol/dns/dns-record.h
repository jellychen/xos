/**
 * @file dns-record.h
 * @brief Decoded DNS resource record.
 */

#ifndef NXR_NET_PROTOCOL_DNS_DNS_RECORD_H
#define NXR_NET_PROTOCOL_DNS_DNS_RECORD_H

#include "dns-type.h"

#include <cstdint>
#include <string>

namespace Net {

/**
 * @brief Holds one DNS answer with its owner, type and remaining TTL.
 */
struct DnsRecord {
    /**
     * @brief Owner name in DNS presentation form without a trailing dot, except for the root.
     */
    std::string name_;

    /**
     * @brief Wire record type.
     */
    DnsType type_ = DnsType::A;

    /**
     * @brief Remaining TTL in seconds, adjusted for the HTTP Age header.
     */
    std::uint32_t ttl_ = 0;

    /**
     * @brief Decoded value. TXT chunks are concatenated as bytes.
     */
    std::string data_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_DNS_DNS_RECORD_H
