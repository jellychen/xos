/**
 * @file decode.cc
 * @brief Decode authored ETC1S and UASTC LDR mipmaps into portable RGBA8 storage.
 */

#include "decode.h"
#include "vendor/config.h"
#include "vendor/transcoder/basisu_transcoder.h"

#include <algorithm>
#include <bit>
#include <mutex>
#include <stdexcept>
#include <string_view>

namespace XOS::Nerion::Detail {
namespace {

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
    // Build shared codec tables once. Individual decodes keep state on their caller's thread.
    static std::once_flag initialized;
    std::call_once(initialized, basist::basisu_transcoder_init);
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

}  // namespace XOS::Nerion::Detail
