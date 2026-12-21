/**
 * @file glitch-playback.cc
 * @brief Prepare displacement and schedule the Three.js r187 GlitchPass bursts.
 */

#include "glitch-playback.h"
#include "../../scene/texture.h"

#include <numbers>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Advance a 32-bit sequence with enough high bits to match a float texture sample.
 * @return Binary fraction read from the upper 24 bits.
 */
double GlitchPlayback::Random() noexcept {
    random_ = random_ * 1664525u + 1013904223u;
    return double(random_ >> 8) * 0x1p-24;
}

/**
 * @brief Select the next interval with the inclusive integer bounds of GlitchPass.
 * @return Number of composed frames between two strong bursts.
 */
unsigned GlitchPlayback::NextInterval() noexcept {
    return 120 + static_cast<unsigned>(121 * Random());
}

/**
 * @brief Generate an immutable displacement map using the same random sequence as the clock.
 * @param options Seed and square map dimensions.
 */
void GlitchPlayback::Initialize(const GlitchOptions& options) {
    // Native textures are row-major from the top. The reference DataTexture starts at UV zero.
    const auto size = static_cast<int>(options.displacement_size_);
    Image      map{
             {size, size},
             std::vector<std::uint8_t>(std::size_t(size) * size * 4, 255)
    };
    random_ = options.seed_;
    for (int y = size - 1; y >= 0; --y) {
        for (int x = 0; x < size; ++x) {
            const auto packed      = static_cast<std::uint32_t>(Random() * 0x1p24);
            const auto texel       = (std::size_t(y) * size + x) * 4;
            map.pixels_[texel]     = static_cast<std::uint8_t>(packed >> 16);
            map.pixels_[texel + 1] = static_cast<std::uint8_t>(packed >> 8);
            map.pixels_[texel + 2] = static_cast<std::uint8_t>(packed);
        }
    }
    constexpr TextureSampling kNearest{
        .magnification_ = TextureSampling::Filter::NEAREST,
        .minification_  = TextureSampling::Filter::NEAREST};
    displacement_ =
        std::make_shared<const Texture>(std::move(map), TextureColorSpace::LINEAR, kNearest);
    map_options_ = options;
    frame_       = 0;
    interval_    = NextInterval();
}

/**
 * @brief Preserve the reference order of random draws for the burst, tail and idle frames.
 * @param options Seed, size and continuous-burst switch for this composition.
 * @return GPU parameters for an active stage, or an empty sample to forward its input.
 */
std::optional<GlitchSample> GlitchPlayback::Advance(const GlitchOptions& options) {
    if (!displacement_ || map_options_.seed_ != options.seed_ ||
        map_options_.displacement_size_ != options.displacement_size_) {
        Initialize(options);
    }
    const auto seed  = Random();
    const bool burst = frame_ == 0 || frame_ == interval_ || options.go_wild_;
    if (!burst && frame_ * 5 >= interval_) {
        // The reference still consumes the scale seed during idle frames.
        ++frame_;
        return std::nullopt;
    }

    const double amount = Random() / (burst ? 30 : 90);
    const double angle  = (2 * Random() - 1) * std::numbers::pi;
    double       x, y, stripX, stripY;
    if (burst) {
        x         = 2 * Random() - 1;
        y         = 2 * Random() - 1;
        stripX    = Random();
        stripY    = Random();
        frame_    = 0;
        interval_ = NextInterval();
    } else {
        stripX = Random();
        stripY = Random();
        x      = 0.6 * Random() - 0.3;
        y      = 0.6 * Random() - 0.3;
    }
    ++frame_;
    return GlitchSample{
        displacement_,
        {float(amount),
          float(stripX),
          float(stripY),
          float(angle),
          float(seed),
          float(x),
          float(y)}
    };
}

}  // namespace XOS::Nerion::Detail
