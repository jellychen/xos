/**
 * @file metadata.cc
 * @brief Implements decoded size hints, CRC-32 and the linked zlib version.
 */

#include "constants.h"
#include "message-codec.h"
#include "system-support.h"

#include <algorithm>
#include <limits>
#include <optional>

#if !defined(XOS_ZLIB_NO_ZLIB)
#include <zlib.h>
#endif
#if !defined(XOS_ZLIB_NO_ZSTD)
#include <zstd.h>
#endif

namespace XOS::Zlib {

/**
 * @brief Read the gzip trailer or Zstandard frame header for a size hint.
 * @param input Borrowed compressed bytes.
 * @param format Wire format of the input.
 * @return The unchecked advertised count, or std::nullopt when unavailable.
 */
std::optional<std::size_t> EstimateDecompressedSize(Bytes input, Format format) noexcept {
    if (GetFormatSupport(format) == SystemSupport::UNSUPPORTED) {
        return std::nullopt;
    }
    if (format == Format::GZIP) {
        // A minimal gzip member has a ten-byte header, a two-byte empty deflate stream,
        // and an eight-byte trailer. Check the signature, codec, and reserved flags first.
        if (input.size() < 20 || input[0] != 0x1f || input[1] != 0x8b || input[2] != 8 ||
            (input[3] & 0xe0) != 0) {
            return std::nullopt;
        }

        // ISIZE is a little-endian byte count for the final member, modulo 2^32.
        const auto size = input.last<4>();
        return static_cast<std::uint32_t>(size[0]) | (static_cast<std::uint32_t>(size[1]) << 8) |
               (static_cast<std::uint32_t>(size[2]) << 16) |
               (static_cast<std::uint32_t>(size[3]) << 24);
    }

#if !defined(XOS_ZLIB_NO_ZSTD)
    if (format == Format::ZSTD && !input.empty()) {
        // Match the decoder's first-frame semantics. A frame can omit its content size.
        const auto size = ZSTD_getFrameContentSize(input.data(), input.size());
        if (size != ZSTD_CONTENTSIZE_UNKNOWN && size != ZSTD_CONTENTSIZE_ERROR &&
            size <= std::numeric_limits<std::size_t>::max()) {
            return static_cast<std::size_t>(size);
        }
    }
#endif
    const auto* codec = Detail::FindMessageCodec(format);
    return codec && codec->estimate_ ? codec->estimate_(input) : std::nullopt;
}

/**
 * @brief Compute the native checksum over contiguous bytes.
 * @param input Bytes borrowed for the call.
 * @param value Initial CRC-32.
 * @return Updated CRC-32.
 */
std::uint32_t Crc32(Bytes input, std::uint32_t value) noexcept {
#if defined(XOS_ZLIB_NO_ZLIB)
    // Preserve incremental CRC-32 even when no zlib library is linked.
    value = ~value;
    for (const auto byte : input) {
        value ^= byte;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value >> 1) ^ ((value & 1U) ? 0xedb88320U : 0U);
        }
    }
    return ~value;
#else
    // Bound each call to the native unsigned length type.
    while (!input.empty()) {
        const auto length = static_cast<uInt>(
            std::min<std::size_t>(input.size(), std::numeric_limits<uInt>::max()));
        value = static_cast<std::uint32_t>(crc32(value, input.data(), length));
        input = input.subspan(length);
    }
    return value;
#endif
}

/**
 * @brief Compute the checksum over the supplied UTF-8 code units.
 * @param input UTF-8 text borrowed for the call.
 * @param value Initial CRC-32.
 * @return Updated CRC-32.
 */
std::uint32_t Crc32(std::string_view input, std::uint32_t value) noexcept {
    return Crc32(AsBytes(input), value);
}

/**
 * @brief Report the packed version of the native zlib headers.
 * @return The native ZLIB_VERNUM or zero without zlib.
 */
int Constants::ZlibVersionNumber() noexcept {
#if defined(XOS_ZLIB_NO_ZLIB)
    return 0;
#else
    return ZLIB_VERNUM;
#endif
}

}  // namespace XOS::Zlib
