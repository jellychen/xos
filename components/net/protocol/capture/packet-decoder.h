/**
 * @file packet-decoder.h
 * @brief Decode ARP and ICMP observations from supplied Ethernet or IP bytes.
 */

#ifndef NXR_NET_PROTOCOL_CAPTURE_PACKET_DECODER_H
#define NXR_NET_PROTOCOL_CAPTURE_PACKET_DECODER_H

#include "captured-packet.h"

#include <optional>
#include <span>

namespace Net {

/**
 * @brief Decode packet data supplied by an application or capture backend.
 */
class PacketDecoder final {
public:

    /**
     * @brief Decode an Ethernet frame carrying ARP, ICMPv4 or ICMPv6.
     * @param frame Borrowed frame bytes, with any VLAN headers intact.
     * @return Owned protocol fields, or an empty result for an unrelated or malformed frame.
     */
    [[nodiscard]] static std::optional<CapturedPacket::Payload> DecodeEthernet(
        std::span<const std::uint8_t> frame);

    /**
     * @brief Decode an IP packet without a link-layer header, as delivered by a tunnel.
     * @param packet Borrowed bytes beginning at an IPv4 or IPv6 header.
     * @return Owned ICMP fields, or an empty result for an unrelated or malformed packet.
     */
    [[nodiscard]] static std::optional<CapturedPacket::Payload> DecodeIp(
        std::span<const std::uint8_t> packet);
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_CAPTURE_PACKET_DECODER_H
