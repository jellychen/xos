/**
 * @file types.h
 * @brief Declares byte buffers used by the compression interfaces.
 */

#ifndef NXR_COMPONENTS_ZLIB_TYPES_H
#define NXR_COMPONENTS_ZLIB_TYPES_H

#include <cstdint>
#include <span>
#include <string_view>
#include <vector>

namespace XOS::Zlib {

/**
 * @brief Wire formats for whole-buffer compression and decompression.
 */
enum class Format {
    /**
     * @brief DEFLATE with gzip headers and trailers.
     */
    GZIP,

    /**
     * @brief DEFLATE with a zlib wrapper.
     */
    ZLIB,

    /**
     * @brief Raw DEFLATE bitstream.
     */
    DEFLATE_RAW,

    /**
     * @brief Brotli bitstream.
     */
    BROTLI,

    /**
     * @brief Zstandard frame.
     */
    ZSTD,

    /**
     * @brief Standard LZ4 frame. The encoder includes the length for nonempty messages.
     */
    LZ4,

    /**
     * @brief Raw LZ4 block without a length prefix. The transport supplies message boundaries.
     */
    LZ4_BLOCK,

    /**
     * @brief Raw Snappy block with its standard varint length, without stream framing.
     */
    SNAPPY,

    /**
     * @brief Raw LZF block without a container or length prefix.
     */
    LZF,
};

/**
 * @brief Owns binary input or output bytes.
 */
using Buffer = std::vector<std::uint8_t>;

/**
 * @brief Borrows contiguous input bytes.
 */
using Bytes = std::span<const std::uint8_t>;

/**
 * @brief View an existing UTF-8 string as codec input.
 * @param input Text whose storage must outlive the returned view.
 * @return The original string bytes, including embedded null bytes.
 */
[[nodiscard]] inline Bytes AsBytes(std::string_view input) noexcept {
    return {reinterpret_cast<const std::uint8_t*>(input.data()), input.size()};
}

}  // namespace XOS::Zlib

#endif
