/**
 * @file jpeg-gain-map.cc
 * @brief Follow JPEG marker lengths and MPF offsets without entering compressed image data.
 */

#include "jpeg-gain-map.h"

#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief JPEG APP1 and APP2 metadata relevant to HDR reconstruction.
 */
struct GainMapHeaders {
    /**
     * @brief MPF TIFF header, starting at its byte-order marker.
     */
    std::span<const std::uint8_t> index_;

    /**
     * @brief Gain-map XMP element text and the ISO descriptor carried by this JPEG.
     */
    std::string_view              xmp_;
    std::span<const std::uint8_t> iso_;
};

/**
 * @brief Read a bounded 16-bit JPEG or TIFF field in its wire byte order.
 * @param bytes Segment containing the field.
 * @param offset Initial byte of the field.
 * @param little True if the TIFF segment is little endian.
 * @return Decoded unsigned value.
 */
std::uint16_t Read16(std::span<const std::uint8_t> bytes, std::size_t offset, bool little = false) {
    if (offset > bytes.size() || bytes.size() - offset < 2) {
        throw std::invalid_argument("Truncated Ultra HDR JPEG metadata");
    }
    const auto first  = bytes[offset];
    const auto second = bytes[offset + 1];
    return static_cast<std::uint16_t>(little ? (second << 8) | first : (first << 8) | second);
}

/**
 * @brief Read a 32-bit field from the MPF TIFF index.
 * @param bytes TIFF index segment.
 * @param offset Initial byte of the field relative to the TIFF header.
 * @param little TIFF byte order.
 * @return Decoded unsigned value.
 */
std::uint32_t Read32(std::span<const std::uint8_t> bytes, std::size_t offset, bool little) {
    const auto first  = std::uint32_t{Read16(bytes, offset, little)};
    const auto second = std::uint32_t{Read16(bytes, offset + 2, little)};
    return little ? (second << 16) | first : (first << 16) | second;
}

/**
 * @brief Recognize a complete signature at the beginning of an encoded JPEG span.
 * @param bytes Encoded primary or auxiliary JPEG candidate.
 * @return True for a JPEG start-of-image marker.
 */
bool IsJpeg(std::span<const std::uint8_t> bytes) noexcept {
    return bytes.size() >= 2 && bytes[0] == 0xff && bytes[1] == 0xd8;
}

/**
 * @brief Read metadata segments before the first JPEG scan.
 * @param jpeg Complete JPEG or the larger file starting with a JPEG.
 * @return Borrowed HDR-related metadata and MPF index views.
 */
GainMapHeaders ReadHeaders(std::span<const std::uint8_t> jpeg) {
    if (!IsJpeg(jpeg)) {
        throw std::invalid_argument("Expected an Ultra HDR JPEG image");
    }
    using namespace std::string_view_literals;
    // The suffix preserves the explicit null delimiter without using a hardcoded length.
    constexpr auto kMpf = "MPF\0"sv;
    constexpr auto kXmp = "http://ns.adobe.com/xap/1.0/\0"sv;
    constexpr auto kIso = "urn:iso:std:iso:ts:21496:-1\0"sv;
    GainMapHeaders headers;
    std::size_t    offset = 2;
    while (offset < jpeg.size() && jpeg[offset] == 0xff) {
        // A JPEG encoder may insert padding bytes before a marker.
        while (offset < jpeg.size() && jpeg[offset] == 0xff) {
            ++offset;
        }
        if (offset == jpeg.size()) {
            break;
        }
        const auto marker = jpeg[offset++];
        // SOS begins compressed data. Never search it for APP markers or JPEG signatures.
        if (marker == 0xda || marker == 0xd9) {
            return headers;
        }
        if (marker == 0 || marker == 0xd8 || (marker >= 0xd0 && marker <= 0xd7)) {
            throw std::invalid_argument("Invalid marker in Ultra HDR JPEG headers");
        }
        if (marker == 1) {
            continue;
        }
        const auto length = Read16(jpeg, offset);
        if (length < 2 || length > jpeg.size() - offset) {
            throw std::invalid_argument("Invalid Ultra HDR JPEG segment size");
        }
        const auto             data = jpeg.subspan(offset + 2, length - 2);
        const std::string_view id{reinterpret_cast<const char*>(data.data()), data.size()};
        if (marker == 0xe1 && id.starts_with(kXmp)) {
            const auto xmp = id.substr(kXmp.size());
            if (xmp.find("http://ns.adobe.com/hdr-gain-map/1.0/") != xmp.npos) {
                headers.xmp_ = xmp;
            }
        } else if (marker == 0xe2 && id.starts_with(kMpf)) {
            headers.index_ = data.subspan(kMpf.size());
        } else if (marker == 0xe2 && id.starts_with(kIso)) {
            headers.iso_ = data.subspan(kIso.size());
        }
        offset += length;
    }
    throw std::invalid_argument("Incomplete Ultra HDR JPEG headers");
}

}  // namespace

/**
 * @brief Use the MP Entry tag to find the auxiliary JPEG that actually carries gain metadata.
 * @param bytes Complete JPEG file that owns the primary and auxiliary images.
 * @return Bounded spans for both pictures and the secondary image's HDR metadata.
 */
JpegGainMap FindJpegGainMap(std::span<const std::uint8_t> bytes) {
    const auto index = ReadHeaders(bytes).index_;
    if (index.empty()) {
        throw std::invalid_argument("Ultra HDR JPEG has no MPF index");
    }
    const auto order  = Read16(index, 0);
    const bool little = order == 0x4949;
    if ((!little && order != 0x4d4d) || Read16(index, 2, little) != 42) {
        throw std::invalid_argument("Invalid Ultra HDR MPF index header");
    }
    const std::size_t ifd  = Read32(index, 4, little);
    const auto        tags = Read16(index, ifd, little);
    if (tags > (index.size() - ifd - 2) / 12) {
        throw std::invalid_argument("Invalid Ultra HDR MPF index directory");
    }

    // TIFF locates the MP Entry table by tag, independent of directory or tag order.
    for (std::size_t i = 0; i < tags; ++i) {
        const auto entry = ifd + 2 + 12 * i;
        if (Read16(index, entry, little) != 0xb002) {
            continue;
        }
        const std::size_t size  = Read32(index, entry + 4, little);
        const std::size_t table = Read32(index, entry + 8, little);
        if (Read16(index, entry + 2, little) != 7 || size < 32 || size % 16 != 0 ||
            table > index.size() || size > index.size() - table) {
            throw std::invalid_argument("Invalid Ultra HDR MPF image table");
        }
        const auto primary = Read32(index, table + 4, little);
        if (Read32(index, table + 8, little) != 0 || primary < 2 || primary > bytes.size()) {
            throw std::invalid_argument("Invalid Ultra HDR primary JPEG extent");
        }
        // Offsets after the primary image are relative to the MPF TIFF header, not the file.
        const auto origin = static_cast<std::size_t>(index.data() - bytes.data());
        for (std::size_t image = 16; image < size; image += 16) {
            const std::size_t relative = Read32(index, table + image + 8, little);
            const std::size_t length   = Read32(index, table + image + 4, little);
            if (relative > bytes.size() - origin) {
                throw std::invalid_argument("Invalid Ultra HDR auxiliary JPEG offset");
            }
            const auto offset = origin + relative;
            if (offset < primary || length < 2 || length > bytes.size() - offset) {
                throw std::invalid_argument("Invalid Ultra HDR auxiliary JPEG extent");
            }
            const auto picture = bytes.subspan(offset, length);
            if (!IsJpeg(picture)) {
                continue;
            }
            const auto gain = ReadHeaders(picture);
            // MPF can contain other pictures, such as a thumbnail before the gain image.
            if (!gain.xmp_.empty() || !gain.iso_.empty()) {
                return {bytes.first(primary), picture, gain.xmp_, gain.iso_};
            }
        }
    }
    throw std::invalid_argument("Ultra HDR JPEG does not contain a gain image");
}

}  // namespace XOS::Nerion::Detail
