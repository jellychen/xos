/**
 * @file wire.h
 * @brief Byte-order helpers shared by the IPv4 wire formats.
 */

#ifndef MINIOS_NET_WIRE_H
#define MINIOS_NET_WIRE_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Reads a network-order 16-bit word from an unaligned buffer.
 * @param bytes Two readable packet bytes.
 * @return Host integer.
 */
[[nodiscard]] inline uint16_t ReadBe16(const uint8_t* bytes) noexcept {
    return static_cast<uint16_t>(bytes[0] << 8 | bytes[1]);
}

/**
 * @brief Reads a network-order 32-bit word from an unaligned buffer.
 * @param bytes Four readable packet bytes.
 * @return Host integer.
 */
[[nodiscard]] inline uint32_t ReadBe32(const uint8_t* bytes) noexcept {
    return static_cast<uint32_t>(ReadBe16(bytes)) << 16 | ReadBe16(bytes + 2);
}

/**
 * @brief Writes a network-order 16-bit word.
 * @param bytes Two writable packet bytes.
 * @param value Host integer.
 */
inline void WriteBe16(uint8_t* bytes, uint16_t value) noexcept {
    bytes[0] = static_cast<uint8_t>(value >> 8);
    bytes[1] = static_cast<uint8_t>(value);
}

/**
 * @brief Writes a network-order 32-bit word.
 * @param bytes Four writable packet bytes.
 * @param value Host integer.
 */
inline void WriteBe32(uint8_t* bytes, uint32_t value) noexcept {
    WriteBe16(bytes, static_cast<uint16_t>(value >> 16));
    WriteBe16(bytes + 2, static_cast<uint16_t>(value));
}

/**
 * @brief Computes the IPv4 pseudo-header sum shared by UDP and TCP.
 * @param source Source IPv4 address.
 * @param destination Destination IPv4 address.
 * @param length Transport header and payload size in bytes.
 * @param protocol IPv4 protocol to account for.
 * @return Initial checksum accumulator before the transport data is added.
 */
[[nodiscard]] inline uint32_t
Ipv4PseudoSum(uint32_t source, uint32_t destination, uint16_t length, uint8_t protocol) noexcept {
    return (source >> 16) + (source & 0xffff) + (destination >> 16) + (destination & 0xffff) +
           protocol + length;
}

/**
 * @brief Adds bytes to an Internet checksum accumulator.
 * @param sum Initial unfolded sum, normally zero or a pseudo-header sum.
 * @param bytes Readable buffer.
 * @param length Byte length of the buffer.
 * @return Unfolded sum with a zero pad for an odd final byte.
 */
[[nodiscard]] inline uint32_t
AccumulateChecksum(uint32_t sum, const uint8_t* bytes, size_t length) noexcept {
    while (length >= 2) {
        sum += ReadBe16(bytes);
        bytes += 2;
        length -= 2;
    }
    return length == 0 ? sum : sum + (static_cast<uint32_t>(*bytes) << 8);
}

/**
 * @brief Folds and complements an Internet checksum accumulator.
 * @param sum Unfolded word sum.
 * @return Complement of the folded 16-bit sum.
 */
[[nodiscard]] inline uint16_t FinishChecksum(uint32_t sum) noexcept {
    sum = (sum & 0xffff) + (sum >> 16);
    return static_cast<uint16_t>(~((sum & 0xffff) + (sum >> 16)));
}

}  // namespace XOS::MiniOS::Detail

#endif
