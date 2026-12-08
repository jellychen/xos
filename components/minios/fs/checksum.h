/**
 * @file checksum.h
 * @brief CRC-32 for immutable images and persistent snapshots.
 */

#ifndef MINIOS_FS_CHECKSUM_H
#define MINIOS_FS_CHECKSUM_H

#include <stddef.h>
#include <stdint.h>

namespace XOS::MiniOS::Detail {

/**
 * @brief Computes an IEEE CRC-32 without a lookup table.
 * @param input Readable bytes covered by the checksum.
 * @param length Number of bytes.
 * @param previous CRC of preceding bytes, or zero at the start of a stream.
 * @return CRC-32 of the supplied span.
 */
[[nodiscard]] inline uint32_t
Checksum(const void* input, size_t length, uint32_t previous = 0) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(input);
    uint32_t    crc   = ~previous;
    for (size_t index = 0; index < length; ++index) {
        crc ^= bytes[index];
        for (unsigned bit = 0; bit < 8; ++bit) {
            crc = crc >> 1 ^ (0xedb88320u & (0u - (crc & 1u)));
        }
    }
    return ~crc;
}

}  // namespace XOS::MiniOS::Detail

#endif
