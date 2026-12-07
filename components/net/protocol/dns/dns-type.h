/**
 * @file dns-type.h
 * @brief Supported DNS record types.
 */

#ifndef NXR_NET_PROTOCOL_DNS_DNS_TYPE_H
#define NXR_NET_PROTOCOL_DNS_DNS_TYPE_H

#include <cstdint>

namespace Net {

/**
 * @brief DNS wire type values supported by DnsClient.
 */
enum class DnsType : std::uint16_t {
    /**
     * @brief IPv4 address.
     */
    A = 1,

    /**
     * @brief Authoritative name server.
     */
    NS = 2,

    /**
     * @brief Canonical name.
     */
    CNAME = 5,

    /**
     * @brief Reverse lookup target.
     */
    PTR = 12,

    /**
     * @brief Mail exchanger and preference.
     */
    MX = 15,

    /**
     * @brief Text record.
     */
    TXT = 16,

    /**
     * @brief IPv6 address.
     */
    AAAA = 28,

    /**
     * @brief Service location.
     */
    SRV = 33,
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_DNS_DNS_TYPE_H
