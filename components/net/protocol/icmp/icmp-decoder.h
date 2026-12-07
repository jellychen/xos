/**
 * @file icmp-decoder.h
 * @brief Decodes ICMPv4 and ICMPv6 payloads.
 */

#ifndef NXR_NET_PROTOCOL_ICMP_ICMP_DECODER_H
#define NXR_NET_PROTOCOL_ICMP_ICMP_DECODER_H

#include "icmp-packet.h"

#include <optional>
#include <span>

namespace Net::Detail {

/**
 * @brief Decode an IP packet carrying ICMP, including echo metadata when present.
 * @param bytes Captured bytes starting at the IP header.
 * @param version Version identified by the link layer.
 * @return Decoded ICMP header, or an empty result for other protocols or short headers.
 */
std::optional<IcmpPacket> DecodeIcmp(std::span<const std::uint8_t> bytes, std::uint8_t version);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_ICMP_ICMP_DECODER_H
