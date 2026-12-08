/**
 * @file packet-decoder.cc
 * @brief Decode ARP and ICMP observations from supplied Ethernet or IP bytes.
 */

#include "packet-decoder.h"
#include "link-payload.h"
#include "packet-wire.h"
#include "protocol/arp/decoder.h"
#include "protocol/icmp/decoder.h"

namespace Net {
namespace {

using Bytes = std::span<const std::uint8_t>;

/**
 * @brief Ethernet protocol identifiers handled by the decoder.
 */
#if NXR_NET_HAS_ARP
constexpr std::uint16_t kArp = 0x0806;
#endif
#if NXR_NET_HAS_ICMP
constexpr std::uint16_t kIpv4 = 0x0800;
constexpr std::uint16_t kIpv6 = 0x86dd;
#endif

}  // namespace

namespace Detail {

/**
 * @brief Decode link-layer payload and nested VLAN headers.
 * @param bytes Borrowed frame bytes.
 * @param offset Offset of the layer-3 header or first VLAN field.
 * @param typeOffset Offset of the protocol identifier in the link header.
 * @return Owned ARP or ICMP fields if the payload is supported.
 */
std::optional<CapturedPacket::Payload>
DecodeLinkPayload(Bytes bytes, std::size_t offset, std::size_t typeOffset) {
    if (bytes.size() < offset || offset < 2 || typeOffset > offset - 2) {
        return std::nullopt;
    }
    auto protocol = ReadPacketWord(bytes, typeOffset);
    while (protocol == 0x8100 || protocol == 0x88a8 || protocol == 0x9100) {
        if (bytes.size() - offset < 4) {
            return std::nullopt;
        }
        protocol = ReadPacketWord(bytes, offset + 2);
        offset += 4;
    }

    const auto payload = bytes.subspan(offset);
    switch (protocol) {
#if NXR_NET_HAS_ARP
    case kArp: return DecodeArp(payload);
#endif
#if NXR_NET_HAS_ICMP
    case kIpv4: return DecodeIcmp(payload, 4);
    case kIpv6: return DecodeIcmp(payload, 6);
#endif
    default: return std::nullopt;
    }
}

}  // namespace Detail

/**
 * @brief Decode a packet with an Ethernet link header.
 * @param frame Borrowed Ethernet frame bytes.
 * @return Owned protocol fields when the frame carries ARP or ICMP.
 */
std::optional<CapturedPacket::Payload> PacketDecoder::DecodeEthernet(Bytes frame) {
    return Detail::DecodeLinkPayload(frame, 14, 12);
}

/**
 * @brief Decode a packet with no link-layer header.
 * @param packet Borrowed bytes beginning at the IP header.
 * @return Owned ICMP fields when the IP packet carries ICMP.
 */
std::optional<CapturedPacket::Payload> PacketDecoder::DecodeIp(Bytes packet) {
    if (packet.empty()) {
        return std::nullopt;
    }
    const auto version = static_cast<std::uint8_t>(packet.front() >> 4);
    if (version != 4 && version != 6) {
        return std::nullopt;
    }
#if NXR_NET_HAS_ICMP
    return Detail::DecodeIcmp(packet, version);
#else
    return std::nullopt;
#endif
}

}  // namespace Net
