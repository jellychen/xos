/**
 * @file clipping-plane.cc
 * @brief Shared validation for global and material clipping equations.
 */

#include "clipping-plane.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

void ValidateClippingPlanes(std::span<const ClippingPlane> planes) {
    if (planes.size() > kSceneClippingPlaneLimit) {
        throw std::invalid_argument("Too many clipping planes");
    }
    for (const auto& plane : planes) {
        const auto& normal = plane.normal_;
        // The shader can normalize any finite vector with a direction.
        if (!std::isfinite(normal.x_) || !std::isfinite(normal.y_) || !std::isfinite(normal.z_) ||
            !std::isfinite(plane.constant_) ||
            (normal.x_ == 0 && normal.y_ == 0 && normal.z_ == 0)) {
            throw std::invalid_argument(
                "Clipping equations require finite coefficients and a nonzero normal");
        }
    }
}

}  // namespace XOS::Nerion::Detail
