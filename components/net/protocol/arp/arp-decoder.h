/**
 * @file arp-decoder.h
 * @brief Decodes IPv4 ARP payloads.
 */

#ifndef NXR_NET_PROTOCOL_ARP_ARP_DECODER_H
#define NXR_NET_PROTOCOL_ARP_ARP_DECODER_H

#include "arp-packet.h"

#include <optional>
#include <span>

namespace Net::Detail {

/**
 * @brief Decode an Ethernet/IPv4 ARP payload.
 * @param bytes Captured payload following the link header.
 * @return Decoded addresses, or an empty result for another format or a short header.
 */
std::optional<ArpPacket> DecodeArp(std::span<const std::uint8_t> bytes);

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_ARP_ARP_DECODER_H
