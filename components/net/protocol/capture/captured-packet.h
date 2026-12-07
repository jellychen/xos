/**
 * @file captured-packet.h
 * @brief Decoded capture result and packet metadata.
 */

#ifndef NXR_NET_PROTOCOL_CAPTURE_CAPTURED_PACKET_H
#define NXR_NET_PROTOCOL_CAPTURE_CAPTURED_PACKET_H

#include "../arp/arp-packet.h"
#include "../icmp/icmp-packet.h"

#include <chrono>
#include <cstdint>
#include <variant>

namespace Net {

/**
 * @brief Owns one decoded ARP or ICMP observation.
 */
struct CapturedPacket {
    using Payload = std::variant<ArpPacket, IcmpPacket>;

    /**
     * @brief Capture timestamp relative to the Unix epoch, in microseconds.
     */
    std::chrono::microseconds timestamp_{};

    /**
     * @brief Number of bytes captured and original packet size on the wire.
     */
    std::uint32_t captured_size_ = 0, wire_size_ = 0;

    /**
     * @brief Decoded protocol data. The result owns its fields across subsequent reads.
     */
    Payload payload_;
};

}  // namespace Net

#endif  // NXR_NET_PROTOCOL_CAPTURE_CAPTURED_PACKET_H
