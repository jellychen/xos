/**
 * @file decode-hdr.h
 * @brief Decodes Radiance RGBE and Ultra HDR JPEG panoramas for environment-map processing.
 */

#ifndef NXR_ASSET_IMAGE_DECODE_HDR_H
#define NXR_ASSET_IMAGE_DECODE_HDR_H

#include "../../core/hdr-image.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <filesystem>

namespace XOS::Nerion::Detail {

/**
 * @brief Choose the interpretation of HDR source pixels before filtering them for the GPU.
 */
enum class HdrDecodeMode {
    /**
     * @brief Recover full scene-linear radiance at single precision.
     */
    FULL_HDR,

    /**
     * @brief Match r187 UltraHDRLoader and HDRLoader with their default half-float textures.
     */
    THREE_JS_R187,
};

/**
 * @brief Snap a nonnegative HDR sample to the half-float value used by the reference loaders.
 * @param radiance Finite linear radiance before quantization.
 * @return Exact float expansion of the truncated, range-limited binary16 value.
 */
[[nodiscard]] inline float QuantizeHdrReference(float radiance) noexcept {
    constexpr float kMinNormal = 0x1p-14f;
    constexpr float kQuantum   = 0x1p-24f;
    constexpr float kMaxValue  = 65504.0f;
    // Half subnormals share one absolute step. Normal values discard 13 mantissa bits.
    if (radiance < kMinNormal) {
        return std::floor(radiance / kQuantum) * kQuantum;
    }
    const auto bits = std::bit_cast<std::uint32_t>(std::min(radiance, kMaxValue));
    return std::bit_cast<float>(bits & ~std::uint32_t{0x1fff});
}

/**
 * @brief Decode a supported HDR panorama into top-down linear RGB.
 * @param path Local HDR panorama path.
 * @param mode Source interpretation for RGBE and sRGB-base Ultra HDR JPEG.
 * @return Decoded dimensions and owned float pixels.
 */
[[nodiscard]] HdrImage DecodeHdrImage(
    const std::filesystem::path& path,
    HdrDecodeMode                mode = HdrDecodeMode::FULL_HDR);

}  // namespace XOS::Nerion::Detail

#endif
