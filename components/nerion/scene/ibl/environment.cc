/**
 * @file environment.cc
 * @brief Bake equirectangular diffuse irradiance and GGX radiance into a portable atlas.
 */

#include "environment.h"
#include "../../asset/image/decode-hdr.h"
#include "../cube-texture.h"
#include "prefiltered-environment.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Retain the baked atlases for lazy upload by each device.
 * @param atlas Prefiltered linear environment, also usable as a compact background.
 * @param detailedSky Optional higher-resolution first band used only by the sky.
 */
Environment::Environment(
    std::shared_ptr<const Texture> atlas,
    std::shared_ptr<const Texture> detailedSky)
    : atlas_(std::move(atlas)), background_binding_(new CubeTexture(atlas_)) {
    if (detailedSky) {
        detailed_background_binding_.reset(new CubeTexture(std::move(detailedSky)));
    }
}

/**
 * @brief Keep the GPU prefilter output addressable without owning its native allocations.
 * @param capture Logical name used to find the current renderer's published atlas.
 */
Environment::Environment(PostCapture capture)
    : capture_(std::move(capture)), background_binding_(new CubeTexture(*capture_)) {
}

/**
 * @brief Select the sharpest usable background or the reusable prefiltered atlas.
 * @param maximumTextureExtent Maximum sampled texture width and height in texels.
 * @param blurred True when the caller samples nonzero roughness bands.
 * @return Borrowed cube binding with stable texture identity.
 */
const std::shared_ptr<const CubeTexture>& Environment::Background(
    int  maximumTextureExtent,
    bool blurred) const noexcept {
    if (!blurred && detailed_background_binding_) {
        const auto size = detailed_background_binding_->Atlas()->GetImage().size_;
        if (std::max(size.width_, size.height_) <= maximumTextureExtent) {
            return detailed_background_binding_;
        }
    }
    return background_binding_;
}

/**
 * @brief Select an immutable atlas that can be sampled on the CPU.
 * @param blurred Whether the caller needs prefiltered roughness bands.
 * @return Texture retained by this environment, or an empty handle for live captures.
 */
const std::shared_ptr<const Texture>& Environment::RadianceAtlas(bool blurred) const noexcept {
    return Background(std::numeric_limits<int>::max(), blurred)->Atlas();
}

/**
 * @brief Load an HDR panorama and bake its diffuse and reflection lighting.
 * @param path Local path to a Radiance HDR or sRGB-base Ultra HDR JPEG image.
 * @param resolution Maximum face detail and texture footprint policy.
 * @return Environment ready to assign to a Scene.
 */
std::shared_ptr<const Environment> Environment::LoadHdr(
    const std::filesystem::path& path,
    Resolution                   resolution) {
    return LoadHdr(path, resolution, HdrDecoding::FULL_RADIANCE);
}

/**
 * @brief Decode HDR pixels in the caller's radiance convention before prefiltering.
 * @param path Local Radiance RGBE or Ultra HDR panorama.
 * @param resolution Face size and sky detail policy.
 * @param decoding Radiance convention applied before any texture filtering.
 * @return A reusable environment ready for lighting or background rendering.
 */
std::shared_ptr<const Environment> Environment::LoadHdr(
    const std::filesystem::path& path,
    Resolution                   resolution,
    HdrDecoding                  decoding) {
    const auto mode  = decoding == HdrDecoding::THREE_JS_R187 ? Detail::HdrDecodeMode::THREE_JS_R187
                                                              : Detail::HdrDecodeMode::FULL_HDR;
    const auto image = Detail::DecodeHdrImage(path, mode);
    const auto count = static_cast<std::size_t>(image.size_.width_) * image.size_.height_ * 3;
    return FromEquirectangular(image.size_, {image.pixels_.get(), count}, resolution);
}

/**
 * @brief Create and cache the built-in three-panel environment.
 * @return Shared studio environment, baked once across all devices.
 */
std::shared_ptr<const Environment> Environment::Studio() {
    static const auto environment = [] {
        // Broad studio fill and three directional panels, in linear scene-referred units.
        const auto key  = glm::normalize(glm::vec3{0.45f, 0.65f, 0.65f});
        const auto fill = glm::normalize(glm::vec3{-0.65f, 0.3f, 0.72f});
        const auto rim  = glm::normalize(glm::vec3{-0.2f, 0.65f, -0.8f});
        return std::shared_ptr<const Environment>{
            new Environment(Detail::BakeEnvironment([=](const glm::vec3& ray) {
                return glm::vec3{0.32f, 0.35f, 0.40f} * (0.72f + 0.28f * ray.y) +
                       glm::vec3{6.5f, 5.8f, 4.6f} * std::exp(13 * (glm::dot(key, ray) - 1)) +
                       glm::vec3{1.9f, 2.6f, 3.5f} * std::exp(9 * (glm::dot(fill, ray) - 1)) +
                       glm::vec3{3.5f, 4.1f, 5.0f} * std::exp(16 * (glm::dot(rim, ray) - 1));
            }))};
    }();
    return environment;
}

/**
 * @brief Bake an authored equirectangular environment for all PBR reflection roughness levels.
 * @param size Dimensions of the top-down source panorama.
 * @param linearRGB Contiguous finite, nonnegative RGB radiance samples.
 * @param resolution Maximum face detail and texture footprint policy.
 * @return Environment whose baked texture owns its radiance data.
 * @throws std::invalid_argument If the input dimensions or sample values are invalid.
 */
std::shared_ptr<const Environment> Environment::FromEquirectangular(
    PixelSize              size,
    std::span<const float> linearRGB,
    Resolution             resolution) {
    if (size.width_ <= 0 || size.height_ <= 0 ||
        static_cast<std::size_t>(size.width_) >
            std::numeric_limits<std::size_t>::max() / 3 / size.height_ ||
        linearRGB.size() != static_cast<std::size_t>(size.width_) * size.height_ * 3) {
        throw std::invalid_argument(
            "Environment requires a complete finite, nonnegative RGB panorama");
    }
    float peak = 0;
    // Determine whether the compact atlas can preserve the full range while validating the input.
    for (const auto value : linearRGB) {
        if (!std::isfinite(value) || value < 0) {
            throw std::invalid_argument(
                "Environment requires a complete finite, nonnegative RGB panorama");
        }
        peak = std::max(peak, value);
    }
    if (linearRGB.size() == 3) {
        // A constant panorama needs no cube faces or convolution.
        return std::shared_ptr<const Environment>{new Environment(
            Detail::BakeUniformEnvironment({linearRGB[0], linearRGB[1], linearRGB[2]}))};
    }
    // Add a sharp prefilter band only when both panorama axes can supply the detail.
    constexpr PixelSize kHighResolutionSource{2048, 1024};
    const bool          highResolution = resolution != Resolution::COMPACT &&
                                size.width_ >= kHighResolutionSource.width_ &&
                                size.height_ >= kHighResolutionSource.height_;
    const auto sample = [&](const glm::vec3& ray) {
        // Wrap longitude across the equirectangular seam and clamp latitude at the poles.
        constexpr float pi = std::numbers::pi_v<float>;
        const float     u  = std::atan2(ray.z, ray.x) / (2 * pi) + 0.5f;
        const float     v  = std::acos(std::clamp(ray.y, -1.0f, 1.0f)) / pi;
        const float     x  = u * size.width_ - 0.5f;
        const float     y =
            std::clamp(v * size.height_ - 0.5f, 0.0f, static_cast<float>(size.height_ - 1));
        const int  left   = static_cast<int>(std::floor(x));
        const int  top    = static_cast<int>(y);
        const int  bottom = std::min(top + 1, size.height_ - 1);
        const auto pixel  = [&](int px, int py) {
            const auto offset =
                (static_cast<std::size_t>(py) * size.width_ + (px + size.width_) % size.width_) * 3;
            // Bound extreme input radiance before accumulating it during the convolution.
            return glm::min(
                glm::vec3{linearRGB[offset], linearRGB[offset + 1], linearRGB[offset + 2]},
                glm::vec3{Detail::kHalfEnvironmentMaximum});
        };
        return glm::mix(
            glm::mix(pixel(left, top), pixel(left + 1, top), x - left),
            glm::mix(pixel(left, bottom), pixel(left + 1, bottom), x - left),
            y - top);
    };

    auto lighting =
        Detail::BakeEnvironment(sample, peak > Detail::kRgbmEnvironmentMaximum, highResolution);
    // The visible cube can use twice the lighting face size for a 2:1 panorama. Preserve
    // 512-texel sky detail for 1K panoramas as well, while smaller sources share the atlas.
    const bool supportsDetailedSky = size.width_ >= 1024 && size.height_ >= 512;
    auto       detailedSky         = supportsDetailedSky && resolution == Resolution::DETAILED_SKY
                                         ? Detail::BakeDetailedSky(sample, highResolution ? 1024 : 512)
                                         : nullptr;
    return std::shared_ptr<const Environment>{
        new Environment(std::move(lighting), std::move(detailedSky))};
}

}  // namespace XOS::Nerion
