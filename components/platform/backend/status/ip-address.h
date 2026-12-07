/**
 * @file ip-address.h
 * @brief Describes a numeric local IPv4 or IPv6 interface address.
 */

#ifndef NXR_PLATFORM_BACKEND_STATUS_IP_ADDRESS_H
#define NXR_PLATFORM_BACKEND_STATUS_IP_ADDRESS_H

#include <cstdint>
#include <optional>
#include <string>

namespace XOS::Platform {

/**
 * @brief Distinguishes the two IP address families.
 */
enum class IpAddressFamily {
    /**
     * @brief A 32-bit IPv4 address.
     */
    IPV4,
    /**
     * @brief A 128-bit IPv6 address.
     */
    IPV6,
};

/**
 * @brief Reports a local unicast address and its interface-specific metadata.
 */
struct IpAddress {
    /**
     * @brief Address family used to interpret the numeric text.
     */
    IpAddressFamily family_ = IpAddressFamily::IPV4;
    /**
     * @brief Numeric address in standard text form, with no IPv6 zone suffix.
     */
    std::string address_;
    /**
     * @brief Number of leading network bits, when supplied by the system.
     */
    std::optional<std::uint8_t> prefix_length_;
    /**
     * @brief Native IPv6 scope identifier when required for a scoped address.
     */
    std::optional<std::uint32_t> scope_id_;

    /**
     * @brief Compares local addresses for inventory change detection.
     * @return True when all reported fields match.
     */
    bool operator==(const IpAddress&) const = default;
};

}  // namespace XOS::Platform

#endif  // NXR_PLATFORM_BACKEND_STATUS_IP_ADDRESS_H
