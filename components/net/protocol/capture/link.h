/**
 * @file link.h
 * @brief Identifies link layers in capture files and native capture backends.
 */

#ifndef NXR_NET_PROTOCOL_CAPTURE_LINK_H
#define NXR_NET_PROTOCOL_CAPTURE_LINK_H

#include "packet.h"

#include <optional>
#include <span>

namespace Net::Detail {

/**
 * @brief File-format link types shared across operating systems.
 */
enum class CaptureLink : std::uint16_t {
    /**
     * @brief BSD loopback with a host-byte-order address family.
     */
    NULL_LOOPBACK = 0,
    /**
     * @brief Ethernet frame, optionally carrying VLAN tags.
     */
    ETHERNET = 1,
    /**
     * @brief IPv4 or IPv6 datagram without a link header.
     */
    RAW_IP = 101,
    /**
     * @brief BSD loopback with a network-byte-order address family.
     */
    LOOPBACK = 108,
    /**
     * @brief Linux cooked capture, version 1.
     */
    LINUX_COOKED = 113,
    /**
     * @brief IPv4 datagram without a link header.
     */
    IPV4 = 228,
    /**
     * @brief IPv6 datagram without a link header.
     */
    IPV6 = 229,
    /**
     * @brief Linux cooked capture, version 2.
     */
    LINUX_COOKED_V2 = 276,
};

/**
 * @brief Check whether the decoder supports a file-format link type.
 * @param linkType Active capture link type.
 * @return True for a link type that can be passed to DecodeCapturePacket.
 */
[[nodiscard]] bool SupportsCaptureLink(CaptureLink linkType) noexcept;

/**
 * @brief Decode a supported packet and preserve its capture metadata.
 * @param linkType Format of the captured link layer.
 * @param bytes Borrowed frame bytes, possibly shorter than wireSize.
 * @param wireSize Original packet length in bytes.
 * @param timestamp Unix epoch timestamp in microseconds.
 * @return Owned observation, or an empty value for an unrelated or malformed packet.
 */
[[nodiscard]] std::optional<CapturedPacket> DecodeCapturePacket(
    CaptureLink                   linkType,
    std::span<const std::uint8_t> bytes,
    std::uint32_t                 wireSize,
    std::chrono::microseconds     timestamp);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_CAPTURE_LINK_H
