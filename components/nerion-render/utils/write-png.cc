/**
 * @file write-png.cc
 * @brief Encodes RGBA8 PNG rows using stored DEFLATE blocks.
 */

#include "write-png.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <random>
#include <span>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Encode a PNG unsigned integer in network byte order.
 * @param value Source value used by the conversion or output written by the reader.
 * @return Four bytes encoding the unsigned value in big-endian order.
 */
constexpr std::array<std::uint8_t, 4> BigEndian(std::uint32_t value) noexcept {
    return {
        std::uint8_t(value >> 24),
        std::uint8_t(value >> 16),
        std::uint8_t(value >> 8),
        std::uint8_t(value)};
}

/**
 * @brief Generate the reflected CRC-32 lookup table required by PNG chunk framing.
 * @return Lookup table used by the PNG CRC calculation.
 */
constexpr auto MakeCrcTable() noexcept {
    std::array<std::uint32_t, 256> table{};
    for (std::uint32_t entry = 0; entry < table.size(); ++entry) {
        auto crc = entry;
        for (int bit = 0; bit < 8; ++bit) {
            crc = (crc >> 1) ^ ((crc & 1) ? 0xedb88320u : 0u);
        }
        table[entry] = crc;
    }
    return table;
}

/**
 * @brief Write a chunk's length, type, payload and CRC.
 * @param out Destination written by this operation.
 * @param type Requested native format or resource type.
 * @param payload Data bytes written in this PNG chunk.
 */
void WriteChunk(std::ostream& out, const char (&type)[5], std::span<const std::uint8_t> payload) {
    constexpr auto table = MakeCrcTable();
    auto           crc   = 0xffffffffu;
    const auto     add   = [&](std::uint8_t byte) { crc = (crc >> 8) ^ table[(crc ^ byte) & 255]; };
    // PNG chunk CRC covers the four-byte type followed by payload, excluding the length fields.
    for (int letter = 0; letter < 4; ++letter) {
        add(static_cast<std::uint8_t>(type[letter]));
    }
    for (auto byte : payload) {
        add(byte);
    }
    const auto size     = BigEndian(static_cast<std::uint32_t>(payload.size()));
    const auto checksum = BigEndian(~crc);
    out.write(reinterpret_cast<const char*>(size.data()), size.size());
    out.write(type, 4);
    if (!payload.empty()) {
        out.write(reinterpret_cast<const char*>(payload.data()), payload.size());
    }
    out.write(reinterpret_cast<const char*>(checksum.data()), checksum.size());
}

/**
 * @brief Stream one scanline at a time. PNG requires straight alpha and a filter byte per row.
 * @param out Destination written by this operation.
 * @param image Image resource accessed by the operation.
 */
void WritePixels(std::ostream& out, const Image& image) {
    constexpr std::size_t                 maximumBlock = 65535;
    constexpr std::array<std::uint8_t, 2> zlibHeader{0x78, 0x01};
    WriteChunk(out, "IDAT", zlibHeader);
    const auto                rowBytes = 4 * static_cast<std::size_t>(image.size_.width_);
    std::vector<std::uint8_t> scanline(rowBytes + 1);
    std::vector<std::uint8_t> block;
    block.reserve(5 + std::min(maximumBlock, scanline.size()));
    // Adler-32 covers the raw scanline bytes, including the filter type.
    std::uint32_t sum         = 1;
    std::uint32_t weightedSum = 0;
    for (int y = 0; y < image.size_.height_; ++y) {
        const auto* rgba = image.pixels_.data() + static_cast<std::size_t>(y) * rowBytes;
        // Convert premultiplied framebuffer samples back to PNG's straight RGB while preserving the
        // original alpha.
        for (std::size_t x = 0; x < rowBytes; x += 4) {
            const unsigned alpha = rgba[x + 3];
            for (unsigned channel = 0; channel < 3; ++channel) {
                scanline[1 + x + channel] =
                    alpha ? static_cast<std::uint8_t>(
                                std::min(255u, (rgba[x + channel] * 255 + alpha / 2) / alpha))
                          : 0;
            }
            scanline[x + 4] = static_cast<std::uint8_t>(alpha);
        }
        for (auto byte : scanline) {
            sum         = (sum + byte) % 65521u;
            weightedSum = (weightedSum + sum) % 65521u;
        }
        // Split long scanlines into stored DEFLATE blocks because their length is represented by a
        // 16-bit field.
        for (auto bytes = std::span{scanline}; !bytes.empty();) {
            const auto count   = std::min(maximumBlock, bytes.size());
            const auto length  = static_cast<std::uint16_t>(count);
            const auto inverse = static_cast<std::uint16_t>(~length);
            const bool last    = y + 1 == image.size_.height_ && bytes.size() == count;
            block              = {
                std::uint8_t(last),
                std::uint8_t(length),
                std::uint8_t(length >> 8),
                std::uint8_t(inverse),
                std::uint8_t(inverse >> 8)};
            block.insert(block.end(), bytes.begin(), bytes.begin() + count);
            WriteChunk(out, "IDAT", block);
            bytes = bytes.subspan(count);
        }
    }
    WriteChunk(out, "IDAT", BigEndian((weightedSum << 16) | sum));
}

}  // namespace

/**
 * @brief Write premultiplied readback as straight-alpha RGBA8 with its output transfer tag.
 * @param image Image to upload, export or replace in the current operation.
 * @param path Filesystem path to the local asset or output file.
 * @param srgb Whether the PNG should carry an sRGB transfer tag.
 */
void WritePng(const Image& image, const std::filesystem::path& path, bool srgb) {
    if (image.size_.width_ <= 0 || image.size_.height_ <= 0 || path.empty() ||
        static_cast<std::uint64_t>(image.size_.width_) * image.size_.height_ * 4 !=
            image.pixels_.size()) {
        throw std::invalid_argument("PNG export requires nonempty pixels and a destination");
    }
    std::random_device random;
    auto               temporary = path;
    temporary += ".nxr-" + std::to_string(random()) + "-" + std::to_string(random()) + ".tmp";
    try {
        std::ofstream out;
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(temporary, std::ios::binary | std::ios::trunc);
        constexpr std::array<std::uint8_t, 8> signature{137, 80, 78, 71, 13, 10, 26, 10};
        out.write(reinterpret_cast<const char*>(signature.data()), signature.size());
        const auto                         width  = BigEndian(image.size_.width_);
        const auto                         height = BigEndian(image.size_.height_);
        const std::array<std::uint8_t, 13> header{
            width[0],
            width[1],
            width[2],
            width[3],
            height[0],
            height[1],
            height[2],
            height[3],
            8,
            6,
            0,
            0,
            0};
        WriteChunk(out, "IHDR", header);
        if (srgb) {
            WriteChunk(out, "sRGB", std::array<std::uint8_t, 1>{0});
        } else {
            WriteChunk(out, "gAMA", BigEndian(100000));
        }
        WritePixels(out, image);
        WriteChunk(out, "IEND", {});
        out.close();
        // Publish only a completed file, also when replacing an earlier capture.
        std::filesystem::rename(temporary, path);
    } catch (...) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw;
    }
}

}  // namespace XOS::Nerion::Detail
