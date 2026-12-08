/**
 * @file dns-wire.h
 * @brief DNS A query encoding and compressed response parsing.
 */

#ifndef MINIOS_USER_DNS_WIRE_H
#define MINIOS_USER_DNS_WIRE_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::User {

// A fully qualified textual name contains at most 253 bytes before the NUL.
constexpr unsigned kDnsNameBytes = 254;
constexpr unsigned kDnsAddresses = 4;

/**
 * @brief Outcome of checking one response against an outstanding query.
 */
enum class DnsResult {
    /**
     * @brief Packet is invalid or does not match the request.
     */
    IGNORE,
    /**
     * @brief At least one matching IPv4 address was returned.
     */
    ANSWER,
    /**
     * @brief Server reported NXDOMAIN.
     */
    NO_NAME,
    /**
     * @brief Name exists without a usable IPv4 answer.
     */
    NO_ADDRESS,
    /**
     * @brief Server could not process this query.
     */
    FAILURE,
    /**
     * @brief Response was truncated and needs a different transport.
     */
    TRUNCATED,
};

/**
 * @brief Emits an Internet A question with recursion requested.
 * @param name Textual hostname, optionally with a trailing dot.
 * @param id Transaction identifier.
 * @param packet Output buffer with space for 272 bytes.
 * @param canonical Output normalized hostname for checking the response.
 * @return Question length, or zero for an invalid hostname.
 */
[[nodiscard]] size_t EncodeDnsQuery(
    const char* name,
    uint16_t    id,
    uint8_t (&packet)[272],
    char (&canonical)[kDnsNameBytes]) noexcept;

/**
 * @brief Validates headers and finds A answers for the requested name or its CNAME chain.
 * @param packet Borrowed DNS message.
 * @param size Number of bytes in the message.
 * @param id Outstanding query identifier.
 * @param canonical Normalized hostname from EncodeDnsQuery.
 * @param addresses Output IPv4 addresses in host order.
 * @param count Receives number of addresses written.
 * @return Classification of the response.
 */
[[nodiscard]] DnsResult ParseDnsAnswer(
    const uint8_t* packet,
    size_t         size,
    uint16_t       id,
    const char*    canonical,
    uint32_t (&addresses)[kDnsAddresses],
    unsigned& count) noexcept;

}  // namespace XOS::MiniOS::User

#endif
