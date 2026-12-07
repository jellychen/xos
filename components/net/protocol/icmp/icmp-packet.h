/**
 * @file icmp-packet.h
 * @brief Decoded ICMPv4 and ICMPv6 fields.
 */

#ifndef NXR_NET_PROTOCOL_ICMP_ICMP_PACKET_H
#define NXR_NET_PROTOCOL_ICMP_ICMP_PACKET_H

#include <array>
#include <cstdint>
#include <optional>

namespace Net {

/**
 * @brief An ICMP message with its outer IP addresses and optional echo identifiers.
 */
struct IcmpPacket {
    /**
     * @brief IP version, either 4 or 6.
     */
    std::uint8_t ip_version_ = 0;

    /**
     * @brief Outer IP addresses in wire order. IPv4 uses the first four bytes.
     */
    std::array<std::uint8_t, 16> source_ip_{}, destination_ip_{};

    /**
     * @brief ICMP message type and type-specific code.
     */
    std::uint8_t type_ = 0, code_ = 0;

    /**
     * @brief Observed checksum field, which may be set by the NIC after capture.
     */
    std::uint16_t checksum_ = 0;

    /**
     * @brief Echo request or reply identifier and sequence. Empty for other message types.
     */
    std::optional<std::uint16_t> identifier_, sequence_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_ICMP_ICMP_PACKET_H
