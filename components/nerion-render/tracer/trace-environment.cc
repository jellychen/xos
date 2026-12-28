/**
 * @file trace-environment.cc
 * @brief Build a luminance-weighted equal-area sphere distribution for environment NEE.
 */

#include "trace-environment.h"
#include "../scene/image-sampler.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Longitude and world-Y cell counts and the resulting sphere density scale.
 */
constexpr int   kColumns = 256, kRows = 128;
constexpr float kTurn              = 2 * std::numbers::pi_v<float>;
constexpr float kInverseSolidAngle = float(kColumns * kRows) / (2 * kTurn);

/**
 * @brief Map a point in the equal-area parameterization to a unit direction.
 * @param column Horizontal cell coordinate, including a fractional position.
 * @param row Vertical cell coordinate, including a fractional position.
 * @return Unit world direction.
 */
glm::vec3 Direction(float column, float row) noexcept {
    const auto phi    = column * (kTurn / kColumns);
    const auto y      = 2 * row / kRows - 1;
    const auto radius = std::sqrt(std::max(0.0f, 1 - y * y));
    return {radius * std::cos(phi), y, radius * std::sin(phi)};
}

}  // namespace

/**
 * @brief Integrate HDR importance weights over the equal-area sphere grid.
 * @param scene Immutable radiance source.
 * @param stop Render cancellation token.
 */
TraceEnvironment::TraceEnvironment(const TraceScene& scene, TraceStopToken stop) {
    if (!scene.environment_ || !(scene.environment_intensity_ > 0)) {
        return;
    }
    if (scene.environment_->GetImage().size_ == PixelSize{1, 1}) {
        uniform_ = true;
        return;
    }
    if (scene.environment_cdf_) {
        cdf_ = scene.environment_cdf_;
        return;
    }
    auto weights = std::make_shared<std::vector<float>>();
    weights->reserve(kColumns * kRows);
    double weight = 0;
    for (int row = 0; row < kRows && !stop.stop_requested(); ++row) {
        for (int column = 0; column < kColumns; ++column) {
            const auto direction = Direction(column + 0.5f, row + 0.5f);
            const auto radiance =
                SampleEnvironmentAtlas(*scene.environment_, direction, scene.environment_rotation_);
            const auto luminance = glm::dot(radiance, glm::vec3{0.2126f, 0.7152f, 0.0722f});
            if (!std::isfinite(luminance)) {
                throw std::invalid_argument("Path tracing requires finite environment radiance");
            }
            // A small uniform floor retains nonzero support in dark cells and at bright edges.
            weight += std::max(luminance, 0.001f);
            weights->push_back(static_cast<float>(weight));
        }
    }
    if (!stop.stop_requested()) {
        cdf_ = std::move(weights);
    }
}

/**
 * @brief Choose an equal-solid-angle cell by its radiance weight.
 * @param random Independent uniform values for selection and within-cell sampling.
 * @return World-space sample direction.
 */
glm::vec3 TraceEnvironment::Sample(glm::vec3 random) const noexcept {
    if (uniform_) {
        return Direction(random.y * kColumns, random.z * kRows);
    }
    const auto selector = std::min(random.x * cdf_->back(), std::nextafter(cdf_->back(), 0.0f));
    const auto index    = std::upper_bound(cdf_->begin(), cdf_->end(), selector) - cdf_->begin();
    return Direction(index % kColumns + random.y, index / kColumns + random.z);
}

/**
 * @brief Recover the sampled cell's probability per steradian.
 * @param direction Unit world direction.
 * @return Density of environment light sampling for this direction.
 */
float TraceEnvironment::Pdf(glm::vec3 direction) const noexcept {
    if (uniform_) {
        return 1 / (2 * kTurn);
    }
    if (!cdf_) {
        return 0;
    }
    const auto azimuth = std::atan2(direction.z, direction.x);
    const auto phi     = azimuth < 0 ? azimuth + kTurn : azimuth;
    const auto col     = std::clamp(static_cast<int>(phi * (kColumns / kTurn)), 0, kColumns - 1);
    const auto row   = std::clamp(static_cast<int>((direction.y + 1) * (kRows / 2)), 0, kRows - 1);
    const auto index = row * kColumns + col;
    const auto previous = index == 0 ? 0.0f : (*cdf_)[index - 1];
    return (((*cdf_)[index] - previous) / cdf_->back()) * kInverseSolidAngle;
}

}  // namespace XOS::Nerion::Detail
