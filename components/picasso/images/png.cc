/**
 * @file png.cc
 * @brief Lossless PNG output using bounded uncompressed DEFLATE blocks.
 */

#include "image.h"
#include "../core/failure.h"

#include "pixel-export.h"

#include <algorithm>
#include <array>
#include <limits>
#include <stdexcept>
#include <string_view>

#if defined(XOS_PICASSO_HAS_FILE_IO)
#include <fstream>
#endif

namespace XOS::Picasso {

namespace {

/**
 * @brief Builds the byte lookup table for the PNG CRC-32 polynomial.
 * @return Table of the CRC update for each possible byte value.
 */
constexpr std::array<std::uint32_t, 256> CrcTable() noexcept {
    std::array<std::uint32_t, 256> table{};
    for (unsigned entry = 0; entry < table.size(); ++entry) {
        auto value = entry;
        for (int bit = 0; bit < 8; ++bit) {
            value = (value >> 1) ^ ((value & 1u) != 0 ? 0xedb88320u : 0);
        }
        table[entry] = value;
    }
    return table;
}

/**
 * @brief Appends a PNG field in big-endian byte order.
 * @param output Encoded byte buffer.
 * @param value Word to encode.
 */
void AppendWord(std::vector<std::uint8_t>& output, std::uint32_t value) {
    for (int shift = 24; shift >= 0; shift -= 8) {
        output.push_back(static_cast<std::uint8_t>(value >> shift));
    }
}

/**
 * @brief Writes one chunk with a CRC covering its type and payload.
 * @param output Encoded PNG.
 * @param type Four-byte PNG chunk type.
 * @param payload Chunk bytes.
 */
void AppendChunk(
    std::vector<std::uint8_t>&    output,
    std::string_view              type,
    std::span<const std::uint8_t> payload) {
    static constexpr auto kTable = CrcTable();
    AppendWord(output, static_cast<std::uint32_t>(payload.size()));
    const std::size_t crcStart = output.size();
    output.insert(output.end(), type.begin(), type.end());
    output.insert(output.end(), payload.begin(), payload.end());
    std::uint32_t crc = 0xffffffffu;
    for (std::size_t index = crcStart; index < output.size(); ++index) {
        crc = kTable[(crc ^ output[index]) & 255u] ^ (crc >> 8);
    }
    AppendWord(output, crc ^ 0xffffffffu);
}

/**
 * @brief Writes zlib-compressed file data using stored blocks and an Adler-32 checksum.
 * @param image Nonempty native premultiplied raster.
 * @param output Partial PNG receiving IDAT chunks.
 * @param rawSize Total number of scanline bytes including PNG filter selectors.
 */
void AppendImageData(const Image& image, std::vector<std::uint8_t>& output, std::size_t rawSize) {
    constexpr std::size_t     kBlockLimit = 65535;
    constexpr unsigned        kModulus    = 65521;
    std::vector<std::uint8_t> block;
    block.reserve(kBlockLimit + 11);
    block.push_back(0x78);
    block.push_back(0x01);
    std::size_t unstarted = rawSize;
    std::size_t room      = 0;
    unsigned    a         = 1;
    unsigned    b         = 0;

    /*
     * The IDAT payloads concatenate into one zlib stream. Store at most one
     * DEFLATE block at a time, while accumulating the wrapper's checksum.
     */
    /**
     * @brief Appends one serialized scanline byte to the compressed stream.
     * @param byte Uncompressed PNG payload byte.
     */
    const auto emit = [&](std::uint8_t byte) {
        if (room == 0) {
            const auto count   = std::min(unstarted, kBlockLimit);
            const auto inverse = static_cast<std::uint16_t>(~count);
            unstarted -= count;
            room = count;
            block.push_back(static_cast<std::uint8_t>(unstarted == 0));
            block.push_back(static_cast<std::uint8_t>(count));
            block.push_back(static_cast<std::uint8_t>(count >> 8));
            block.push_back(static_cast<std::uint8_t>(inverse));
            block.push_back(static_cast<std::uint8_t>(inverse >> 8));
        }
        block.push_back(byte);
        a += byte;
        if (a >= kModulus) {
            a -= kModulus;
        }
        b += a;
        if (b >= kModulus) {
            b -= kModulus;
        }
        if (--room == 0) {
            if (unstarted == 0) {
                AppendWord(block, (b << 16) | a);
            }
            AppendChunk(output, "IDAT", block);
            block.clear();
        }
    };

    for (int y = 0; y < image.Height(); ++y) {
        /*
         * Filter type zero preserves the RGBA bytes generated from this row.
         */
        emit(0);
        const auto row = image.Row(y);
        for (const auto pixel : row) {
            std::array<std::uint8_t, 4> rgba{};
            Detail::StorePixel(rgba.data(), pixel, PixelFormat::RGBA8888);
            for (const auto byte : rgba) {
                emit(byte);
            }
        }
    }
}

}

/**
 * @brief Encodes a nonempty image as a standard RGBA PNG.
 * @return PNG signature and encoded chunks.
 * @throws std::invalid_argument If either dimension is zero.
 * @throws std::length_error If scanline storage overflows the address space.
 */
std::vector<std::uint8_t> Image::EncodePng() const {
    if (width_ == 0 || height_ == 0) {
        Detail::Fail<std::invalid_argument>("Picasso cannot export an empty PNG");
    }
    const auto rowSize = static_cast<std::size_t>(width_) * 4 + 1;
    const auto height  = static_cast<std::size_t>(height_);
    if (height > std::numeric_limits<std::size_t>::max() / rowSize) {
        Detail::Fail<std::length_error>("Picasso PNG exceeds addressable storage");
    }

    std::vector<std::uint8_t> output{137, 80, 78, 71, 13, 10, 26, 10};
    std::vector<std::uint8_t> header;
    header.reserve(13);
    AppendWord(header, static_cast<std::uint32_t>(width_));
    AppendWord(header, static_cast<std::uint32_t>(height_));
    header.insert(header.end(), {8, 6, 0, 0, 0});
    AppendChunk(output, "IHDR", header);
    AppendImageData(*this, output, rowSize * height);
    AppendChunk(output, "IEND", {});
    return output;
}

#if defined(XOS_PICASSO_HAS_FILE_IO)
/**
 * @brief Encodes an image and checks the complete file write.
 * @param path Destination filename.
 */
void Image::SavePng(const std::filesystem::path& path) const {
    const auto encoded = EncodePng();
    if (encoded.size() > static_cast<std::size_t>(std::numeric_limits<std::streamsize>::max())) {
        Detail::Fail<std::length_error>("Picasso PNG exceeds file stream limits");
    }
    std::ofstream file(path, std::ios::binary);
    if (!file.write(
            reinterpret_cast<const char*>(encoded.data()),
            static_cast<std::streamsize>(encoded.size()))) {
        Detail::Fail<std::runtime_error>("Picasso could not save the PNG file");
    }
    file.close();
    if (!file) {
        Detail::Fail<std::runtime_error>("Picasso could not finish writing the PNG file");
    }
}
#endif

}
