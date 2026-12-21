/**
 * @file rotation.h
 * @brief Convert panorama orientations into world and sampling transforms without moving pixels.
 */

#ifndef NXR_RENDER_SCENE_IBL_ROTATION_H
#define NXR_RENDER_SCENE_IBL_ROTATION_H

#include "panorama-rotation.h"

#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Transform a light direction from panorama space into the scene.
 * @param angles Intrinsic angles and their composition order.
 * @return Unit quaternion mapping a local source to its world-space shadow direction.
 */
[[nodiscard]] inline glm::quat EnvironmentToWorld(const PanoramaRotation& angles) noexcept {
    /*
     * Each rotation acts on a local axis. Preserve the parent-to-child multiplication
     * order for the forward transform. Lookup rays invert the complete product once.
     */
    const auto x = glm::angleAxis(angles.x_, glm::vec3{1, 0, 0});
    const auto y = glm::angleAxis(angles.y_, glm::vec3{0, 1, 0});
    const auto z = glm::angleAxis(angles.z_, glm::vec3{0, 0, 1});
    switch (angles.order_) {
    case EulerOrder::XZY: return x * z * y;
    case EulerOrder::YXZ: return y * x * z;
    case EulerOrder::YZX: return y * z * x;
    case EulerOrder::ZXY: return z * x * y;
    case EulerOrder::ZYX: return z * y * x;
    default:              return x * y * z;
    }
}

/**
 * @brief Pack the inverse orientation for a world-to-atlas lookup.
 * @param angles Orientation of the authored panorama in radians.
 * @return Yaw cosine and sine with zero padding, or inverse quaternion W, Y, X, Z.
 */
[[nodiscard]] inline glm::vec4 EnvironmentLookup(const PanoramaRotation& angles) noexcept {
    /*
     * A level horizon needs just the original two coefficients. Leave the
     * other lanes zero so all fragments of the draw take the same short path.
     */
    if (angles.x_ == 0 && angles.z_ == 0) {
        return {std::cos(angles.y_), -std::sin(angles.y_), 0, 0};
    }

    /*
     * At a quarter turn the other two angles can cancel exactly. Zero X and Z
     * select the yaw shader path, which expects a full angle rather than a half angle.
     */
    const auto inverse = glm::conjugate(EnvironmentToWorld(angles));
    if (inverse.x == 0 && inverse.z == 0) {
        return {1 - 2 * inverse.y * inverse.y, 2 * inverse.w * inverse.y, 0, 0};
    }
    return {inverse.w, inverse.y, inverse.x, inverse.z};
}

}  // namespace XOS::Nerion::Detail
#endif
