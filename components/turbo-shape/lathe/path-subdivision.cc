/**
 * @file path-subdivision.cc
 * @brief Preserves the profile sampling order and winding conventions of the lathe tool.
 */

#include "path-subdivision.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::TS::Lathe {

/**
 * @brief Evaluates each span using the same single precision parameter grid.
 * @param path Connected cubic profile.
 * @param segmentsCount Number of intervals on each span. Zero clears the buffer.
 * @throws std::length_error When the sample count would overflow the container.
 */
void PathSubdivision::Performer(const Path& path, size_t segmentsCount) {
    Clear();
    if (segmentsCount == 0 || path.Empty()) {
        return;
    }
    if (path.CurvesCount() > (samples_.max_size() - 1) / segmentsCount) {
        throw std::length_error("Lathe profile exceeds sample capacity");
    }

    /*
     * Emit shared knots once. Multiplying by the rounded reciprocal preserves the
     * endpoint rounding used by the original uniform sampler.
     */
    samples_.reserve(1 + path.CurvesCount() * segmentsCount);
    const float interval = 1.0f / static_cast<float>(segmentsCount);
    samples_.push_back(path.CurveAt(0).Interpolate(0));
    for (size_t span = 0; span < path.CurvesCount(); ++span) {
        const auto curve = path.CurveAt(span);
        for (size_t i = 1; i <= segmentsCount; ++i) {
            samples_.push_back(curve.Interpolate(interval * static_cast<float>(i)));
        }
    }
}

/**
 * @brief Orients the sampled polygon for outward faces, closing the area sum by a chord.
 */
void PathSubdivision::CorrectOrder() noexcept {
    if (Empty()) {
        return;
    }

    /*
     * A straight generatrix has no signed area. The upper endpoint then starts the fan.
     */
    float area = 0.0f;
    if (samples_.size() > 2) {
        for (size_t i = 0; i < samples_.size(); ++i) {
            const auto& a = samples_[i];
            const auto& b = samples_[i + 1 == samples_.size() ? 0 : i + 1];
            area += a.x * b.y - b.x * a.y;
        }
    }

    if (Base::IsZero(0.5f * area) ? samples_.front().y < samples_.back().y : area > 0.0f) {
        std::reverse(samples_.begin(), samples_.end());
    }
}

}
