/**
 * @file decode.cc
 * @brief Decode WebP directly into memory owned by the NXR texture image.
 */

#include "decode.h"

#include <src/webp/decode.h>

#include <cstring>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Identify the RIFF/WEBP signature before passing a texture to any raster decoder.
 * @param bytes Encoded texture bytes.
 * @return True when the signature describes a WebP container.
 */
bool IsWebp(std::span<const std::uint8_t> bytes) noexcept {
    // RIFF is shared by other formats. Check its form identifier at byte eight as well.
    return bytes.size() >= 12 && std::memcmp(bytes.data(), "RIFF", 4) == 0 &&
           std::memcmp(bytes.data() + 8, "WEBP", 4) == 0;
}

/**
 * @brief Decode the complete image into its final CPU-side RGBA8 allocation.
 * @param bytes Encoded WebP data with a RIFF header.
 * @return Owned RGBA8 pixels in encoded row order.
 */
Image DecodeWebp(std::span<const std::uint8_t> bytes) {
    // A material texture has one image. Animated containers require a timeline and compositing.
    WebPBitstreamFeatures features{};
    if (WebPGetFeatures(bytes.data(), bytes.size(), &features) != VP8_STATUS_OK ||
        features.width <= 0 || features.height <= 0) {
        throw std::runtime_error("Invalid WebP texture header");
    }
    if (features.has_animation) {
        throw std::runtime_error("WebP textures require a still image");
    }

    // Check both libwebp's signed row stride and the total allocation in bytes.
    constexpr auto kChannels = 4;
    if (features.width > std::numeric_limits<int>::max() / kChannels) {
        throw std::length_error("WebP texture row exceeds the decoder limit");
    }
    const auto stride = features.width * kChannels;
    Image      image{
             {features.width, features.height},
             {}
    };
    if (static_cast<std::size_t>(stride) > image.pixels_.max_size() / features.height) {
        throw std::length_error("WebP texture exceeds the image allocation limit");
    }
    image.pixels_.resize(static_cast<std::size_t>(stride) * features.height);
    // The Into API writes straight RGBA and lets the texture retain the allocation directly.
    if (!WebPDecodeRGBAInto(
            bytes.data(), bytes.size(), image.pixels_.data(), image.pixels_.size(), stride)) {
        throw std::runtime_error("Could not decode WebP texture");
    }
    return image;
}

}  // namespace XOS::Nerion::Detail
