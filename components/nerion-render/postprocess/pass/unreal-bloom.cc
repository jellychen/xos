/**
 * @file unreal-bloom.cc
 * @brief Plans the live ranges of the five-scale HDR highlight pyramid.
 */

#include "unreal-bloom.h"
#include "scratch.h"
#include "../../adapter/frame.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Round positive dimensions up on each successive halving, including odd extents.
 * @param size Physical extent of the previous level.
 * @return Extent of the next level, clamped by rounding to at least one pixel.
 */
PixelSize HalfExtent(PixelSize size) noexcept {
    return {(size.width_ + 1) / 2, (size.height_ + 1) / 2};
}

}  // namespace

/**
 * @brief Plan the same five scales for an individual View or a composited frame.
 * @param frame Recorded frame and its intermediate images.
 * @param source Completed linear or display-space color at this stack position.
 * @param target Output for the additive combination of color and halo.
 * @param effect Controls and optional tints for the pass.
 */
void AppendUnrealBloom(Frame& frame, unsigned source, unsigned target, const PostEffect& effect) {
    constexpr auto kLevels = UnrealBloomOptions::level_count_;
    // Gaussian(i) = center * decay^(i*i). The shader reconstructs adjacent weights with
    // successive multiplications, then uses one bilinear sample for each pair of taps.
    static const auto kKernels = [] {
        std::array<std::array<float, 2>, kLevels> kernels{};
        for (unsigned level = 0; level < kLevels; ++level) {
            const double sigma = (6 + 4 * level) / 3.0;
            kernels[level]     = {
                static_cast<float>(0.39894 / sigma),
                static_cast<float>(std::exp(-0.5 / (sigma * sigma)))};
        }
        return kernels;
    }();

    const auto halfSize = HalfExtent(frame.targets_[source].size_);
    auto       size     = halfSize;
    // Preserve the original and final output even if their extents coincide with a 1x1 mip.
    std::array<unsigned, kLevels + 2> occupied{source, target};
    auto input = AcquireScratch(frame, size, true, std::span{occupied}.first(2));
    frame.passes_.emplace_back(PostProcessPass{
        source, input, {PostEffect::UNREAL_BLOOM_EXTRACT, {effect.parameters_[2]}}
    });

    UnrealBloomCompositePass resolve{};
    const auto*              tints = effect.UnrealBloomTints();
    for (unsigned level = 0; level < kLevels; ++level) {
        auto live             = std::span{occupied}.first(level + 3);
        live.back()           = input;
        const auto horizontal = AcquireScratch(frame, size, true, live);
        live.back()           = horizontal;
        // The extraction image is dead after the first horizontal blur, so the vertical
        // pass can overwrite it. All previous vertical results stay live until resolve.
        const auto vertical  = AcquireScratch(frame, size, true, live);
        live.back()          = vertical;
        const float tapCount = static_cast<float>(6 + 4 * level);
        const auto& kernel   = kKernels[level];
        frame.passes_.emplace_back(PostProcessPass{
            input,
            horizontal,
            {PostEffect::UNREAL_BLOOM_BLUR, {tapCount, 1.0f / size.width_, kernel[0], kernel[1]}}
        });
        frame.passes_.emplace_back(PostProcessPass{
            horizontal,
            vertical,
            {PostEffect::UNREAL_BLOOM_BLUR,
              {-tapCount, 1.0f / size.height_, kernel[0], kernel[1]}}
        });
        resolve.levels_[level] = vertical;
        const float fineWeight = (kLevels - level) * 0.2f;
        const float gain       = 3 * effect.parameters_[0] *
                           std::lerp(fineWeight, 1.2f - fineWeight, effect.parameters_[1]);
        const auto tint = tints ? (*tints)[level] : Vec3{1, 1, 1};
        for (const float channel : {tint.x_, tint.y_, tint.z_}) {
            if (!std::isfinite(channel * gain) || channel < 0) {
                throw std::invalid_argument("Invalid NXR Unreal Bloom tint or intensity");
            }
        }
        resolve.gains_[4 * level]     = tint.x_ * gain;
        resolve.gains_[4 * level + 1] = tint.y_ * gain;
        resolve.gains_[4 * level + 2] = tint.z_ * gain;
        input                         = vertical;
        size                          = HalfExtent(size);
    }

    // The horizontal passes are finished. Reuse a half-resolution scratch image for the
    // composite so only the full-resolution additive resolve touches the original color.
    resolve.target_ = AcquireScratch(frame, halfSize, true, occupied);
    frame.passes_.emplace_back(resolve);
    frame.passes_.emplace_back(
        PostProcessPass{source, target, PostEffect::UNREAL_BLOOM, resolve.target_});
}

}  // namespace XOS::Nerion::Detail
