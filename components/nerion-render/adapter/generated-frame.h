/**
 * @file generated-frame.h
 * @brief Pack the generated coordinate axes used by Geometry Tangent.
 */

#ifndef NXR_RENDER_ADAPTER_GENERATED_FRAME_H
#define NXR_RENDER_ADAPTER_GENERATED_FRAME_H

#include "draw.h"
#include "../svm/geometry-fields.h"

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Capture local XY center and inverse extent for a generated Z-axis tangent.
 * @param draw Current immutable geometry and material pair.
 * @return Center and scale, with collapsed dimensions mapped to zero.
 */
[[nodiscard]] inline glm::vec4 GeneratedFrame(const Draw& draw) noexcept {
    if (!draw.geometry_ || !(GeometryFields(draw.Material().Standard()) & kTangentFields)) {
        return {};
    }
    const auto& bounds = draw.geometry_->LocalBounds();
    if (!bounds) {
        return {};
    }
    const auto x = bounds->maximum_.x_ - bounds->minimum_.x_;
    const auto y = bounds->maximum_.y_ - bounds->minimum_.y_;
    return {bounds->center_.x_, bounds->center_.y_, x > 0 ? 1.f / x : 0.f, y > 0 ? 1.f / y : 0.f};
}

}  // namespace XOS::Nerion::Detail

#endif
