/**
 * @file address.h
 * @brief Numeric endpoints used by the memberlist protocol.
 */

#ifndef XOS_MEMBERLIST_ADDRESS_H
#define XOS_MEMBERLIST_ADDRESS_H

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace XOS::Memberlist {

/**
 * @brief Holds an IPv4 or IPv6 address and a host-order port.
 */
struct Address {
    /**
     * @brief Address in network byte order. IPv4 uses the first four bytes.
     */
    std::array<std::uint8_t, 16> ip_{};

    /**
     * @brief Significant bytes in ip_, or zero for an unspecified family.
     */
    std::uint8_t size_ = 0;

    /**
     * @brief Host-order TCP and UDP port. Zero requests an ephemeral bind port.
     */
    std::uint16_t port_ = 0;

    /**
     * @brief Parses an IP literal without performing DNS.
     * @param ip IPv4 or IPv6 text without brackets or scope.
     * @param port Host-order endpoint port.
     * @return Numeric endpoint, or an endpoint with size_ zero.
     */
    [[nodiscard]] static Address Parse(std::string_view ip, std::uint16_t port);

    /**
     * @brief Formats the numeric host and port.
     * @return Host and port, with IPv6 enclosed in brackets.
     */
    [[nodiscard]] std::string ToString() const;

    /**
     * @brief Compares endpoints after normalization of IPv4-mapped addresses.
     * @param other Endpoint to compare.
     * @return True if all fields match.
     */
    bool operator==(const Address& other) const = default;
};

}

#endif
