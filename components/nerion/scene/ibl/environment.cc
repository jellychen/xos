/**
 * @file environment.cc
 * @brief Bake equirectangular diffuse irradiance and GGX radiance into a portable atlas.
 */

#include "environment.h"
#include "../../asset/image/decode-hdr.h"
#include "prefiltered-environment.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Retain the baked atlas for lazy upload by each device.
 * @param atlas Prefiltered linear environment encoded into an immutable texture.
 */
Environment::Environment(std::shared_ptr<const Texture> atlas) : atlas_(std::move(atlas)) {
}

/**
 * @brief Keep the GPU prefilter output addressable without owning its native allocations.
 * @param capture Logical name used to find the current renderer's published atlas.
 */
Environment::Environment(PostCapture capture) : capture_(std::move(capture)) {
}

/**
 * @brief Load an HDR panorama and bake its diffuse and reflection lighting.
 * @param path Local path to a Radiance HDR image.
 * @return Environment ready to assign to a Scene.
 */
std::shared_ptr<const Environment> Environment::LoadHdr(const std::filesystem::path& path) {
    const auto image = Detail::DecodeHdrImage(path);
    const auto count = static_cast<std::size_t>(image.size_.width_) * image.size_.height_ * 3;
    return FromEquirectangular(image.size_, {image.pixels_.get(), count});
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
 * @return Environment whose baked texture owns its radiance data.
 * @throws std::invalid_argument If the input dimensions or sample values are invalid.
 */
std::shared_ptr<const Environment> Environment::FromEquirectangular(
    PixelSize              size,
    std::span<const float> linearRGB) {
    if (size.width_ <= 0 || size.height_ <= 0 ||
        static_cast<std::size_t>(size.width_) >
            std::numeric_limits<std::size_t>::max() / 3 / size.height_ ||
        linearRGB.size() != static_cast<std::size_t>(size.width_) * size.height_ * 3 ||
        std::ranges::any_of(
            linearRGB, [](float value) { return !std::isfinite(value) || value < 0; })) {
        throw std::invalid_argument(
            "Environment requires a complete finite, nonnegative RGB panorama");
    }
    if (linearRGB.size() == 3) {
        // A constant panorama needs no cube faces or convolution.
        return std::shared_ptr<const Environment>{new Environment(
            Detail::BakeUniformEnvironment({linearRGB[0], linearRGB[1], linearRGB[2]}))};
    }
    return std::shared_ptr<const Environment>{
        new Environment(Detail::BakeEnvironment([&](const glm::vec3& ray) {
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
                const auto offset = (static_cast<std::size_t>(py) * size.width_ +
                                     (px + size.width_) % size.width_) *
                                    3;
                return glm::vec3{linearRGB[offset], linearRGB[offset + 1], linearRGB[offset + 2]};
            };
            return glm::mix(
                glm::mix(pixel(left, top), pixel(left + 1, top), x - left),
                glm::mix(pixel(left, bottom), pixel(left + 1, bottom), x - left),
                y - top);
        }))};
}

}  // namespace XOS::Nerion
