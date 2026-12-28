/**
 * @file light-environment.cc
 * @brief Build compact linear panoramas for the shared PBR environment pipeline.
 */
#include "light-environment.h"
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>
#include <glm/vec3.hpp>
#include <cstring>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Sample a broad sky, bounced ground light and a directional HDR key.
 * @param dawn Choose warm low sunlight or a high sun through a cool canopy.
 * @return Filtered radiance using the same path as a loaded HDR panorama.
 */
std::shared_ptr<const Environment> BakeSky(bool dawn) {
    constexpr int                         width  = 128;
    constexpr int                         height = 64;
    constexpr float                       pi     = std::numbers::pi_v<float>;
    std::array<float, width * height * 3> pixels{};
    const auto                            key =
        glm::normalize(dawn ? glm::vec3{.8f, .23f, -.55f} : glm::vec3{-.35f, .85f, .36f});
    const auto sun = dawn ? glm::vec3{12.f, 5.2f, 1.7f} : glm::vec3{4.f, 5.1f, 6.5f};
    const auto sky = dawn ? glm::vec3{.51f, .38f, .33f} : glm::vec3{.25f, .46f, .5f};
    for (int y = 0; y < height; ++y) {
        const float a = pi * ((y + .5f) / height);
        for (int x = 0; x < width; ++x) {
            const float     b = pi * (2 * (x + .5f) / width - 1);
            const glm::vec3 ray{std::sin(a) * std::cos(b), std::cos(a), std::sin(a) * std::sin(b)};
            const auto      base = sky * (.82f + .53f * ray.y);
            const auto rgb = base + sun * std::exp((dawn ? 22.f : 10.f) * (glm::dot(ray, key) - 1));
            for (int i = 0; i < 3; ++i) {
                pixels[3 * (y * width + x) + i] = rgb[i];
            }
        }
    }
    return Environment::FromEquirectangular(
        {width, height}, pixels, Environment::Resolution::COMPACT);
}
}

/**
 * @brief Multiply RGB after convolution. Keep the RGBM multiplier and half-float alpha intact.
 * @param linear Per-channel transmittance of the tint.
 * @return A new lighting atlas for this view, without modifying the shared source.
 */
std::shared_ptr<const Environment> Environment::TintedLighting(glm::vec3 linear) const {
    if (!atlas_ || !glm::all(glm::greaterThanEqual(linear, glm::vec3(0))) ||
        !glm::all(glm::lessThanEqual(linear, glm::vec3(1)))) {
        throw std::invalid_argument("A static environment and normalized tint are required");
    }
    std::shared_ptr<const Texture> texture;
    if (atlas_->IsRgba16f()) {
        const auto                 bytes = atlas_->PixelBytes();
        std::vector<std::uint16_t> pixels(bytes.size() / sizeof(std::uint16_t));
        std::memcpy(pixels.data(), bytes.data(), bytes.size());
        for (std::size_t i = 0; i < pixels.size(); i += 4) {
            for (int c = 0; c < 3; ++c) {
                pixels[i + c] = glm::packHalf1x16(glm::unpackHalf1x16(pixels[i + c]) * linear[c]);
            }
        }
        texture =
            Texture::FromRgba16f(atlas_->GetImage().size_, std::move(pixels), atlas_->Sampling());
    } else {
        auto image = atlas_->GetImage();
        for (std::size_t i = 0; i < image.pixels_.size(); i += 4) {
            for (int c = 0; c < 3; ++c) {
                image.pixels_[i + c] =
                    static_cast<std::uint8_t>(image.pixels_[i + c] * linear[c] + .5f);
            }
        }
        texture =
            std::make_shared<Texture>(std::move(image), atlas_->ColorSpace(), atlas_->Sampling());
    }
    auto result           = std::shared_ptr<Environment>(new Environment(std::move(texture)));
    result->source_count_ = source_count_;
    for (unsigned i = 0; i < source_count_; ++i) {
        auto& lobe = result->sources_[i];
        lobe       = sources_[i];
        lobe.energy_ *= linear;
        lobe.fill_ *= linear;
    }
    return result;
}

/**
 * @brief Bake each source at most once, independent of camera and energy changes.
 * @param preset Requested radiance distribution.
 * @return Device-independent immutable environment.
 */
std::shared_ptr<const Environment> LightingMap(LightEnvironment preset) {
    if (preset == LightEnvironment::DAWN) {
        static const auto dawn = BakeSky(true);
        return dawn;
    }
    if (preset == LightEnvironment::FOREST) {
        static const auto forest = BakeSky(false);
        return forest;
    }
    return Environment::Studio();
}
}
