/**
 * @file format.h
 * @brief Little-endian fields shared by the redo stream and immutable B+ tree pages.
 */

#ifndef STRATA_FS_METADATA_FORMAT_H
#define STRATA_FS_METADATA_FORMAT_H

#include "../database/record.h"

namespace XOS::Strata::Detail::Metadata {

/**
 * @brief Fixed sector size, tombstone value and bounded journal region.
 */
constexpr unsigned kSector   = 4096;
constexpr unsigned kDeleted  = 65535;
constexpr Number   kLogLimit = 4LL << 20;
constexpr Number   kPageBase = kSector;
constexpr unsigned kPageSize = 32768;

/**
 * @brief Decode a little-endian field without aligned loads.
 * @param bytes Start of a bounded field.
 * @param length Field width in bytes, at most eight.
 * @return Decoded unsigned integer.
 */
inline std::uint64_t Get(const unsigned char* bytes, unsigned length) noexcept {
    std::uint64_t result = 0;
    while (length) {
        result = (result << 8) | bytes[--length];
    }
    return result;
}

/**
 * @brief Encode a fixed-width integer identically on every host.
 * @param bytes Writable field.
 * @param value Representable integer.
 * @param length Field width in bytes.
 */
inline void Put(unsigned char* bytes, std::uint64_t value, unsigned length) noexcept {
    for (unsigned i = 0; i < length; ++i) {
        bytes[i] = static_cast<unsigned char>(value);
        value >>= 8;
    }
}

/**
 * @brief Compute chained CRC32C of a bounded range with a portable fallback.
 * @param previous Finalized checksum of preceding blocks, zero at a checkpoint.
 * @param bytes Borrowed bytes.
 * @param size Range length in bytes.
 * @return Finalized CRC32C.
 */
std::uint32_t Checksum(std::uint32_t previous, const unsigned char* bytes, unsigned size) noexcept;

}

#endif
