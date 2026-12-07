/**
 * @file arp-packet.h
 * @brief Decoded Ethernet/IPv4 ARP addresses.
 */

#ifndef NXR_NET_PROTOCOL_ARP_ARP_PACKET_H
#define NXR_NET_PROTOCOL_ARP_ARP_PACKET_H

#include <array>
#include <cstdint>

namespace Net {

/**
 * @brief Ethernet/IPv4 ARP payload in wire byte order.
 */
struct ArpPacket {
    /**
     * @brief ARP operation, typically 1 for a request or 2 for a reply.
     */
    std::uint16_t operation_ = 0;

    /**
     * @brief Sender and target Ethernet hardware addresses.
     */
    std::array<std::uint8_t, 6> sender_mac_{}, target_mac_{};

    /**
     * @brief Sender and target IPv4 addresses.
     */
    std::array<std::uint8_t, 4> sender_ip_{}, target_ip_{};
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_ARP_ARP_PACKET_H
