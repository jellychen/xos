/**
 * @file arp-decoder.cc
 * @brief Decodes IPv4 ARP payloads.
 */

#include "arp-decoder.h"
#include "../capture/packet-wire.h"

#include <algorithm>

namespace Net::Detail {

/**
 * @brief Decode an Ethernet/IPv4 ARP payload.
 * @param bytes Captured payload following the link header.
 * @return Decoded addresses, or an empty result for another format or a short header.
 */
std::optional<ArpPacket> DecodeArp(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 28 || ReadPacketWord(bytes, 0) != 1 || ReadPacketWord(bytes, 2) != 0x0800 ||
        bytes[4] != 6 || bytes[5] != 4) {
        return std::nullopt;
    }
    ArpPacket arp;
    arp.operation_ = ReadPacketWord(bytes, 6);
    std::copy_n(bytes.begin() + 8, 6, arp.sender_mac_.begin());
    std::copy_n(bytes.begin() + 14, 4, arp.sender_ip_.begin());
    std::copy_n(bytes.begin() + 18, 6, arp.target_mac_.begin());
    std::copy_n(bytes.begin() + 24, 4, arp.target_ip_.begin());
    return arp;
}

}  // namespace Net::Detail
