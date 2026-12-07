/**
 * @file link-payload.h
 * @brief Internal Ethernet and cooked link payload decoding.
 */

#ifndef NXR_NET_PROTOCOL_CAPTURE_LINK_PAYLOAD_H
#define NXR_NET_PROTOCOL_CAPTURE_LINK_PAYLOAD_H

#include "packet-decoder.h"

namespace Net::Detail {

/**
 * @brief Decode link-layer payload and nested VLAN headers.
 * @param bytes Borrowed frame bytes.
 * @param offset Offset of the layer-3 header or first VLAN field.
 * @param typeOffset Offset of the protocol identifier in the link header.
 * @return Owned ARP or ICMP fields if the payload is supported.
 */
std::optional<CapturedPacket::Payload>
DecodeLinkPayload(std::span<const std::uint8_t> bytes, std::size_t offset, std::size_t typeOffset);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_CAPTURE_LINK_PAYLOAD_H
