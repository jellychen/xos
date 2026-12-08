/**
 * @file dns-record.h
 * @brief Decoded resource records used during a LanHello scan.
 */

#ifndef XOS_LANHELLO_DNS_RECORD_H
#define XOS_LANHELLO_DNS_RECORD_H

#include <cstdint>
#include <string>

namespace XOS::LanHello::Detail {

/**
 * @brief DNS record types used for service enumeration and resolution.
 */
enum class DnsType : unsigned {
    /**
     * @brief IPv4 address.
     */
    A = 1,
    /**
     * @brief Pointer to a service instance.
     */
    PTR = 12,
    /**
     * @brief Service metadata.
     */
    TXT = 16,
    /**
     * @brief IPv6 address.
     */
    AAAA = 28,
    /**
     * @brief Target host and port.
     */
    SRV = 33,
};

/**
 * @brief Stores validated DNS record data independently of its original packet.
 */
struct DnsRecord {
    /**
     * @brief Type of the resource record.
     */
    DnsType type_;

    /**
     * @brief Normalized, escaped owner name.
     */
    std::string owner_;

    /**
     * @brief Target, decoded display name or numeric address, depending on type.
     */
    std::string value_;

    /**
     * @brief Resource lifetime in seconds. Zero withdraws the matching record.
     */
    std::uint32_t ttl_ = 0;

    /**
     * @brief TCP port for an SRV record, or zero for other types.
     */
    std::uint16_t port_ = 0;

    /**
     * @brief Whether the response updates a unique mDNS record set.
     */
    bool flush_ = false;
};

}  // namespace XOS::LanHello::Detail

#endif  // XOS_LANHELLO_DNS_RECORD_H
