/**
 * @file format.h
 * @brief Shared version-one ROF wire constants and endian helpers.
 */

#ifndef NXR_ROF_DETAIL_FORMAT_H
#define NXR_ROF_DETAIL_FORMAT_H

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <system_error>

namespace XOS::Rof::Detail {

/**
 * @brief Header signature including the format version.
 */
inline constexpr std::array<std::uint8_t, 8> kMagic{'R', 'O', 'F', 0, 1, 0, 0, 0};

/**
 * @brief Bytes in each index prefix and in the footer, respectively.
 */
inline constexpr std::size_t kRecordSize = 32;
inline constexpr std::size_t kFooterSize = 16;

/**
 * @brief Logical bytes per compression block, excluding the final short block.
 */
inline constexpr std::size_t kBlockSize = 256 * 1024;

/**
 * @brief Wire timestamp used when modification time is unavailable.
 */
inline constexpr auto kNoTime = std::numeric_limits<std::int64_t>::min();

/**
 * @brief Index record storage kinds encoded as 32-bit little-endian values.
 */
enum class StorageKind : std::uint32_t {
    /**
     * @brief Zero-length directory entry.
     */
    DIRECTORY,

    /**
     * @brief Contiguous raw file bytes.
     */
    RAW,

    /**
     * @brief Raw or compressed blocks followed by their cumulative stored ends.
     */
    BLOCKS,
};

/**
 * @brief Decode a little-endian integer without alignment requirements.
 * @tparam T Unsigned 32-bit or 64-bit wire integer.
 * @param bytes Beginning of a readable range of sizeof(T) bytes.
 * @return Decoded integer.
 */
template <class T>
[[nodiscard]] T Load(const std::uint8_t* bytes) noexcept {
    T value = 0;
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        value |= static_cast<T>(bytes[i]) << (8 * i);
    }
    return value;
}

/**
 * @brief Encode a little-endian integer without alignment requirements.
 * @tparam T Unsigned 32-bit or 64-bit wire integer.
 * @param bytes Beginning of a writable range of sizeof(T) bytes.
 * @param value Integer to encode.
 */
template <class T>
void Store(std::uint8_t* bytes, T value) noexcept {
    for (std::size_t i = 0; i < sizeof(T); ++i) {
        bytes[i] = static_cast<std::uint8_t>(value >> (8 * i));
    }
}

/**
 * @brief Compute the number of blocks required by a logical file length.
 * @param size Logical byte count.
 * @return Number of blocks including a final short block, if present.
 */
[[nodiscard]] inline std::uint64_t CountBlocks(std::uint64_t size) noexcept {
    return size / kBlockSize + (size % kBlockSize != 0);
}

/**
 * @brief Report invalid or damaged archive contents.
 * @return Generic archive format error.
 */
[[nodiscard]] inline std::error_code BadArchive() noexcept {
    return std::make_error_code(std::errc::illegal_byte_sequence);
}

}  // namespace XOS::Rof::Detail

#endif  // NXR_ROF_DETAIL_FORMAT_H
