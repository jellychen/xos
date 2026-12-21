/**
 * @file gaussian-splats.cc
 * @brief Validate and retain object-space Gaussian data shared by SceneViews.
 */

#include "gaussian-splats.h"
#include "gaussian-projection-cache.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS::Nerion {

/**
 * @brief Check imported values once before camera-dependent math and draw submission.
 * @param splats Object-space Gaussians.
 * @param harmonics Interleaved higher-order color coefficients.
 * @param colorSpace Authored RGB encoding.
 */
GaussianSplats::GaussianSplats(
    std::vector<GaussianSplat> splats,
    std::vector<float>         harmonics,
    TextureColorSpace          colorSpace)
    : splats_(std::move(splats)), harmonics_(std::move(harmonics)), color_space_(colorSpace) {
    if (splats_.empty() || splats_.size() > std::size_t(std::numeric_limits<int>::max())) {
        throw std::invalid_argument("Gaussian geometry requires a nonempty native instance range");
    }
    const auto stride = harmonics_.size() / splats_.size();
    if (harmonics_.size() % splats_.size() != 0 ||
        (stride != 0 && stride != 9 && stride != 24 && stride != 45) ||
        std::ranges::any_of(harmonics_, [](float value) { return !std::isfinite(value); })) {
        throw std::invalid_argument("Invalid Gaussian spherical harmonic stream");
    }
    for (auto& splat : splats_) {
        const auto& [x, y, z]       = splat.position_;
        const auto& [sx, sy, sz]    = splat.scale_;
        const auto& [r, g, b, a]    = splat.color_;
        const auto& [w, qx, qy, qz] = splat.rotation_;
        const double length = std::hypot(std::hypot(double(w), qx), std::hypot(double(qy), qz));
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z) || !std::isfinite(sx) ||
            !std::isfinite(sy) || !std::isfinite(sz) || !(sx > 0 && sy > 0 && sz > 0) ||
            !(length > 0) || !std::isfinite(length) || !std::isfinite(r) || !std::isfinite(g) ||
            !std::isfinite(b) || !(a >= 0 && a <= 1)) {
            throw std::invalid_argument("Invalid Gaussian position, scale, rotation or color");
        }
        // A unit quaternion keeps covariance scale independent of the exported rotation norm.
        for (auto& component : splat.rotation_) {
            component = static_cast<float>(component / length);
        }
    }
    projection_ = std::make_unique<GaussianProjectionCache>(*this);
}

/**
 * @brief Release cached projections along with their source.
 */
GaussianSplats::~GaussianSplats() = default;

/**
 * @brief Keep one deterministic sample per source interval and preserve approximate footprint.
 * @param maximum Positive number of instances allowed in the preview.
 * @return Standalone cloud retaining the source's color encoding and sampled SH coefficients.
 * @throws std::invalid_argument If maximum is zero.
 */
std::shared_ptr<GaussianSplats> GaussianSplats::CreatePreview(std::size_t maximum) const {
    if (maximum == 0) {
        throw std::invalid_argument("A Gaussian preview must contain at least one instance");
    }
    const auto                 count  = std::min(maximum, splats_.size());
    const auto                 stride = harmonics_.size() / splats_.size();
    const auto                 spread = std::sqrt(double(splats_.size()) / double(count));
    std::vector<GaussianSplat> samples;
    std::vector<float>         harmonics;
    samples.reserve(count);
    harmonics.reserve(count * stride);
    const auto widen = [spread](float width) {
        return static_cast<float>(
            std::min(width * spread, double(std::numeric_limits<float>::max())));
    };
    for (std::uint64_t i = 0; i < count; ++i) {
        // A different offset in each interval avoids regular stripes in spatially ordered files.
        const auto begin  = i * splats_.size() / count;
        const auto end    = (i + 1) * splats_.size() / count;
        const auto offset = (i * UINT64_C(0x9e3779b97f4a7c15)) >> 32;
        const auto index  = static_cast<std::size_t>(begin + offset % (end - begin));
        auto       sample = splats_[index];
        // The projected area grows by the inverse sampling rate. This keeps preview density
        // closer to the authored cloud without changing the full-resolution instances.
        sample.scale_ = {widen(sample.scale_.x_), widen(sample.scale_.y_), widen(sample.scale_.z_)};
        samples.push_back(sample);
        if (stride) {
            const auto first = harmonics_.begin() + index * stride;
            harmonics.insert(harmonics.end(), first, first + stride);
        }
    }
    return std::make_shared<GaussianSplats>(std::move(samples), std::move(harmonics), color_space_);
}

}  // namespace XOS::Nerion
