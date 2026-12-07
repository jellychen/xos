/**
 * @file packet-wire.h
 * @brief Reads network-order capture fields.
 */

#ifndef NXR_NET_PROTOCOL_CAPTURE_PACKET_WIRE_H
#define NXR_NET_PROTOCOL_CAPTURE_PACKET_WIRE_H

#include <common/memory/endian.h>

#include <span>

namespace Net::Detail {

/**
 * @brief Read an unaligned network-order field.
 * @param bytes Buffer containing both bytes of the field.
 * @param offset Starting offset in the buffer.
 * @return Host-order value.
 */
inline std::uint16_t ReadPacketWord(std::span<const std::uint8_t> bytes, std::size_t offset) {
    return XOS::Common::ReadBigEndian<std::uint16_t>(bytes.subspan(offset)).value();
}

}  // namespace Net::Detail

#endif  // NXR_NET_PROTOCOL_CAPTURE_PACKET_WIRE_H
