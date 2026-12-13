/**
 * @file decode.cc
 * @brief Decode authored Basis material and environment mipmaps into portable textures.
 */

#include "decode.h"
#include "../../scene/cube-layout.h"
#include "../../scene/ibl/cube-level.h"
#include "vendor/config.h"
#include "vendor/transcoder/basisu_transcoder.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <bit>
#include <mutex>
#include <stdexcept>
#include <string_view>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Serialize the first codec table initialization across HDR and LDR asset workers.
 */
void InitializeBasis() {
    static std::once_flag initialized;
    std::call_once(initialized, basist::basisu_transcoder_init);
}

/**
 * @brief Check that optional text metadata does not require a channel or orientation transform.
 * @param value Borrowed KTX2 value, including the parser's NUL terminator.
 * @param expected Value specified for glTF material images.
 * @return True when the key is absent or agrees with the required value.
 */
bool MatchesMetadata(const basisu::uint8_vec* value, std::string_view expected) {
    if (!value) {
        return true;
    }
    const auto bytes = std::span{value->data(), value->size()};
    // The transcoder appends NUL even when the file already contains a terminator.
    return bytes.size() >= expected.size() &&
           std::ranges::equal(bytes.first(expected.size()), expected) &&
           std::ranges::all_of(bytes.subspan(expected.size()), [](auto byte) { return byte == 0; });
}

}  // namespace

/**
 * @brief Read the container identifier before dispatching to Basis Universal.
 * @param bytes Borrowed image data.
 * @return True if the full 12-byte KTX2 identifier matches.
 */
bool IsKtx2(std::span<const std::uint8_t> bytes) noexcept {
    // Shared identifier from the codec implementation, including both newline markers.
    const auto signature = std::span{basist::g_ktx2_file_identifier};
    return bytes.size() >= signature.size() &&
           std::ranges::equal(bytes.first(signature.size()), signature);
}

/**
 * @brief Transcode each requested level after its extent and output size have been validated.
 * @param bytes Complete KTX2 container borrowed by the transcoder until it returns.
 * @param includeMipmaps Whether the consumer can use levels beyond level zero.
 * @return The authored RGBA8 texels in top-down glTF order.
 * @throws std::runtime_error For invalid, unsupported or undecodable input.
 * @throws std::length_error If decoded mip bytes would exceed 256 MiB.
 */
std::vector<Image> DecodeKtx2(std::span<const std::uint8_t> bytes, bool includeMipmaps) {
    InitializeBasis();
    basist::ktx2_transcoder decoder;
    if (bytes.size() > UINT32_MAX ||
        !decoder.init(bytes.data(), static_cast<std::uint32_t>(bytes.size()))) {
        throw std::runtime_error("Invalid Basis Universal KTX2 texture");
    }

    // Match the KHR_texture_basisu 2D LDR profile and the renderer's straight-alpha image order.
    const auto& header = decoder.get_header();
    const auto  scheme = header.m_supercompression_scheme;
    const bool  etc1s  = decoder.is_etc1s() && scheme == basist::KTX2_SS_BASISLZ;
    const bool  uastc  = decoder.is_uastc() &&
                       (scheme == basist::KTX2_SS_NONE || scheme == basist::KTX2_SS_ZSTANDARD);
    if ((!etc1s && !uastc) || header.m_vk_format != 0 || header.m_type_size != 1 ||
        header.m_pixel_depth != 0 || decoder.get_faces() != 1 || decoder.get_layers() != 0 ||
        decoder.get_width() % 4 != 0 || decoder.get_height() % 4 != 0 ||
        (decoder.get_dfd_flags() & 1) != 0 ||
        !MatchesMetadata(decoder.find_key("KTXorientation"), "rd") ||
        !MatchesMetadata(decoder.find_key("KTXswizzle"), "rgba")) {
        throw std::runtime_error("KTX2 texture requires a straight-alpha 2D glTF Basis image");
    }

    // Validate the mip chain before any transcoder output or Zstandard scratch allocation.
    const auto width      = decoder.get_width();
    const auto height     = decoder.get_height();
    const auto levelCount = decoder.get_levels();
    const auto readCount  = includeMipmaps ? levelCount : 1u;
    if (!width || !height || !levelCount || levelCount > std::bit_width(std::max(width, height))) {
        throw std::runtime_error("Invalid KTX2 mip extent or level count");
    }
    constexpr std::uint64_t kLimit = 256ull * 1024 * 1024;
    std::uint64_t           total  = 0;
    for (unsigned level = 0; level < levelCount; ++level) {
        const std::uint64_t w     = std::max(1u, width >> level);
        const std::uint64_t h     = std::max(1u, height >> level);
        const auto&         index = decoder.get_level_index()[level];
        // UASTC LDR uses one 16-byte block per 4x4 region, including partial tail blocks.
        if (uastc) {
            const auto expected = ((w + 3) / 4) * ((h + 3) / 4) * 16;
            const auto declared = scheme == basist::KTX2_SS_ZSTANDARD
                                      ? index.m_uncompressed_byte_length.get_uint64()
                                      : index.m_byte_length.get_uint64();
            if (declared != expected) {
                throw std::runtime_error("KTX2 UASTC level size does not match its extent");
            }
        }
        if (level < readCount) {
            const auto pixels = w * h;
            if (pixels > (kLimit - total) / 4) {
                throw std::length_error("KTX2 decoded image storage exceeds 256 MiB");
            }
            total += pixels * 4;
        }
    }
    if (!decoder.start_transcoding()) {
        throw std::runtime_error("Could not initialize KTX2 texture decoding");
    }

    // ETC1S carries a second grayscale data plane in the alpha slice. glTF interprets GGG as
    // green data, whereas the same slice in an RGBA image remains straight alpha.
    const bool redGreen = etc1s && decoder.get_dfd_total_samples() == 2 &&
                          decoder.get_dfd_channel_id0() == basist::KTX2_DF_CHANNEL_ETC1S_RRR &&
                          decoder.get_dfd_channel_id1() == basist::KTX2_DF_CHANNEL_ETC1S_GGG;
    std::vector<Image> images;
    images.reserve(readCount);
    for (unsigned level = 0; level < readCount; ++level) {
        const auto w = std::max(1u, width >> level);
        const auto h = std::max(1u, height >> level);
        // The storage bound above makes the pixel count and the signed extents representable.
        auto& image = images.emplace_back();
        image.size_ = {static_cast<int>(w), static_cast<int>(h)};
        image.pixels_.resize(static_cast<std::size_t>(w) * h * 4);
        if (!decoder.transcode_image_level(
                level,
                0,
                0,
                image.pixels_.data(),
                w * h,
                basist::transcoder_texture_format::cTFRGBA32,
                0,
                w,
                h)) {
            throw std::runtime_error("Could not transcode a KTX2 mip level to RGBA8");
        }
        if (redGreen) {
            for (std::size_t offset = 0; offset < image.pixels_.size(); offset += 4) {
                image.pixels_[offset + 1] = image.pixels_[offset + 3];
                image.pixels_[offset + 3] = 255;
            }
        }
    }
    return images;
}

/**
 * @brief Unpack each authored roughness band directly into its final atlas rows.
 * @param bytes Borrowed KTX2 container with linear UASTC HDR blocks.
 * @param size Output atlas extent. Unchanged on failure.
 * @return RGBA16F channels including neighboring face borders.
 */
std::vector<std::uint16_t> DecodePrefilteredKtx2(
    std::span<const std::uint8_t> bytes,
    PixelSize&                    size) {
    InitializeBasis();
    basist::ktx2_transcoder decoder;
    if (!IsKtx2(bytes) || bytes.size() > UINT32_MAX ||
        !decoder.init(bytes.data(), static_cast<std::uint32_t>(bytes.size()))) {
        throw std::runtime_error("Invalid KTX2 environment");
    }

    /*
     * The sampler infers the roughness range from the atlas width. Refuse
     * truncated chains and ordinary mip tails before allocating any output.
     */
    const auto& header = decoder.get_header();
    const auto  scheme = header.m_supercompression_scheme;
    const auto  base   = decoder.get_width();
    const auto  levels = decoder.get_levels();
    if ((base != 256 && base != 512) || decoder.get_height() != base ||
        levels != std::bit_width(base) - 3 || decoder.get_faces() != 6 ||
        decoder.get_layers() != 0 || header.m_pixel_depth != 0 || header.m_type_size != 1 ||
        !decoder.is_hdr_4x4() || header.m_vk_format != basist::KTX2_FORMAT_ASTC_4x4_SFLOAT_BLOCK ||
        decoder.get_dfd_transfer_func() != basist::KTX2_KHR_DF_TRANSFER_LINEAR ||
        (scheme != basist::KTX2_SS_NONE && scheme != basist::KTX2_SS_ZSTANDARD) ||
        !MatchesMetadata(decoder.find_key("KTXorientation"), "rd") ||
        !MatchesMetadata(decoder.find_key("KTXswizzle"), "rgba")) {
        throw std::runtime_error("Expected a complete linear UASTC HDR prefiltered cube");
    }

    /*
     * Each 4 by 4 block contains 16 bytes. Validate all six faces together
     * since the Zstandard decoder operates on an entire mip at a time.
     */
    for (unsigned level = 0; level < levels; ++level) {
        const auto& index  = decoder.get_level_index()[level];
        const auto  side   = base >> level;
        const auto  offset = index.m_byte_offset.get_uint64();
        const auto  length = index.m_byte_length.get_uint64();
        if (!length || offset > bytes.size() || length > bytes.size() - offset ||
            index.m_uncompressed_byte_length.get_uint64() != 6 * side * side ||
            (scheme == basist::KTX2_SS_NONE && length != 6 * side * side)) {
            throw std::runtime_error("Invalid KTX2 cube level bounds");
        }
    }
    if (!decoder.start_transcoding()) {
        throw std::runtime_error("Cannot start KTX2 cube decoding");
    }

    const auto atlas = CompactCubeAtlasSize(base, levels - 1, 8);
    std::vector<std::uint16_t> pixels(std::size_t(atlas.width_) * atlas.height_ * 4);
    for (unsigned level = 0; level < levels; ++level) {
        const int side = static_cast<int>(base >> level);
        const auto offset = [&](int face, int x, int y) {
            return CompactCubeOffset(base, level, face, x, y);
        };
        /*
         * A row pitch in texels lets the codec skip gutters and adjacent
         * tiles. The last row still has a full gutter below it in the atlas.
         */
        for (int face = 0; face < 6; ++face) {
            /*
             * Authored cubemaps use the opposite X axis to a captured
             * environment. Reflecting X swaps the two X faces and reverses
             * the local column direction on all six faces, at every mip.
             */
            const int destination = face < 2 ? 1 - face : face;
            auto*     target      = pixels.data() + offset(destination, 0, 0);
            if (!decoder.transcode_image_level(
                    level, 0, face, target, atlas.width_ * side,
                    basist::transcoder_texture_format::cTFRGBA_HALF, 0, atlas.width_, side)) {
                throw std::runtime_error("Could not transcode a KTX2 HDR cube face");
            }
            for (int y = 0; y < side; ++y) {
                auto* row = target + y * atlas.width_ * 4;
                for (int x = 0; x < side / 2; ++x) {
                    std::swap_ranges(row + 4 * x, row + 4 * (x + 1), row + 4 * (side - x - 1));
                }
            }
        }

        /*
         * Seam interpolation needs valid neighbors on all six faces. Keep
         * interiors in half precision and convert only the border samples.
         */
        const auto read = [&](int face, int x, int y) {
            const auto* p = pixels.data() + offset(face, x, y);
            return glm::vec3{glm::unpackHalf1x16(p[0]), glm::unpackHalf1x16(p[1]),
                             glm::unpackHalf1x16(p[2])};
        };
        const auto write = [&](int face, int x, int y, const glm::vec3& color) {
            auto* p = pixels.data() + offset(face, x, y);
            p[0] = glm::packHalf1x16(color.r);
            p[1] = glm::packHalf1x16(color.g);
            p[2] = glm::packHalf1x16(color.b);
            p[3] = glm::packHalf1x16(1.0f);
        };
        FillCubeGutters(side, read, write);
    }
    size = atlas;
    return pixels;
}

}  // namespace XOS::Nerion::Detail
