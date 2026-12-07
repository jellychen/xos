/**
 * @file halftone.cc
 * @brief Records the RGB halftone pass and sizes its optional sparse mark atlas.
 */

#include "halftone.h"
#include "halftone-atlas.h"
#include "scratch.h"
#include "../../adapter/frame.h"

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Schedule the input sampling cache when neighboring pixels can share its measurements.
 * @param frame Frame and transient attachment pool.
 * @param source Completed image index.
 * @param target Distinct color destination.
 * @param options Validated color plate geometry and blend configuration.
 */
void AppendHalftone(
    Frame&                 frame,
    unsigned               source,
    unsigned               target,
    const HalftoneOptions& options) {
    // Work in physical pixels. Small marks use half the pitch for their feather.
    const auto   size      = frame.targets_[source].size_;
    const float  radius    = options.radius_;
    const float  antialias = std::min(radius * 0.5f, 1.25f);
    HalftonePass resolve{
        source,
        target,
        {static_cast<float>(size.width_),
          static_cast<float>(size.height_),
          radius, antialias,
          options.rotations_[0],
          options.rotations_[1],
          options.rotations_[2],
          options.scatter_,
          options.blending_,
          static_cast<float>(options.shape_),
          static_cast<float>(options.blend_),
          options.grayscale_ ? 1.0f : 0.0f}
    };

    // Scattered corners depend on the nearest cell, so they cannot share a regular cache.
    // Very small pitches cost more to cache, and large pitches magnify quantization at edges.
    const bool needsMarks =
        options.blending_ != 0 || options.blend_ != HalftoneOptions::Blend::LINEAR;
    if (!needsMarks || options.scatter_ != 0 || radius < 3 || radius > 64) {
        frame.passes_.emplace_back(resolve);
        return;
    }

    // Shader offsets for the three bases, atlas split, and three integer cell origins.
    constexpr std::size_t kBasisOffset  = 12;
    constexpr std::size_t kAtlasSplit   = 18;
    constexpr std::size_t kOriginOffset = 20;
    PixelSize             plateSize{};
    // Project both source axes onto each rotated grid. Include the outer corners used when the
    // source pixel lies in an incomplete cell at its boundary.
    for (std::size_t plate = 0; plate < options.rotations_.size(); ++plate) {
        const auto  angle                               = options.rotations_[plate];
        const float c                                   = std::cos(angle);
        const float s                                   = std::sin(angle);
        resolve.controls_[kBasisOffset + 2 * plate]     = c;
        resolve.controls_[kBasisOffset + 2 * plate + 1] = s;
        const std::array projections{
            static_cast<double>(c) * size.width_ / radius,
            static_cast<double>(s) * size.height_ / radius,
            static_cast<double>(-s) * size.width_ / radius,
            static_cast<double>(c) * size.height_ / radius};
        // Each interval is a sum of two projected axis intervals, both starting at the origin.
        for (std::size_t axis = 0; axis < 2; ++axis) {
            const double a  = projections[2 * axis];
            const double b  = projections[2 * axis + 1];
            const auto low  = static_cast<int>(std::floor(std::min(a, 0.0) + std::min(b, 0.0))) - 1;
            const auto high = static_cast<int>(std::ceil(std::max(a, 0.0) + std::max(b, 0.0))) + 1;
            resolve.controls_[kOriginOffset + 2 * plate + axis] = static_cast<float>(low);
            auto& extent = axis == 0 ? plateSize.width_ : plateSize.height_;
            extent       = std::max(extent, high - low + 1);
        }
    }

    // The second half stores blue. RGBA8 avoids requiring float color attachments on ES 3.0.
    const PixelSize atlasSize{2 * plateSize.width_, plateSize.height_};
    const auto      atlasArea = std::int64_t(atlasSize.width_) * atlasSize.height_;
    const auto      inputArea = std::int64_t(size.width_) * size.height_;
    const auto      limit     = std::max(size.width_, size.height_);
    if (atlasArea <= inputArea / 2 && atlasSize.width_ <= limit && atlasSize.height_ <= limit) {
        resolve.controls_[kAtlasSplit] = static_cast<float>(plateSize.width_);
        resolve.atlas_ = AcquireScratch(frame, atlasSize, false, std::array{source, target});
        // The resolve consumes the atlas immediately, leaving its attachment available to the
        // following View or frame effect in the same submission.
        frame.passes_.emplace_back(HalftoneAtlasPass{source, *resolve.atlas_, resolve.controls_});
    }
    frame.passes_.emplace_back(resolve);
}

}  // namespace XOS::Nerion::Detail
