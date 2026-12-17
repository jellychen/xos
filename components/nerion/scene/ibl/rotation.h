/**
 * @file rotation.h
 * @brief Convert authored XYZ angles into world and sampling transforms without rotating pixels.
 */

#ifndef NXR_SCENE_IBL_ROTATION_H
#define NXR_SCENE_IBL_ROTATION_H

#include "../../core/vec3.h"

#include <cmath>
#include <glm/gtc/quaternion.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Transform a light direction from panorama space into the scene.
 * @param angles Intrinsic XYZ angles in radians, as used by Three.js Euler.
 * @return Unit quaternion mapping a local source to its world-space shadow direction.
 */
[[nodiscard]] inline glm::quat EnvironmentToWorld(const Vec3& angles) noexcept {
    /*
     * The order matters for combined rotations. Construct the same Rx Ry Rz
     * used for material cubes instead of relying on GLM's default Euler order.
     */
    return glm::angleAxis(angles.x_, glm::vec3{1, 0, 0}) *
           glm::angleAxis(angles.y_, glm::vec3{0, 1, 0}) *
           glm::angleAxis(angles.z_, glm::vec3{0, 0, 1});
}

/**
 * @brief Pack the inverse orientation for a world-to-atlas lookup.
 * @param angles Orientation of the authored panorama in radians.
 * @return Yaw cosine and sine with zero padding, or inverse quaternion W, Y, X, Z.
 */
[[nodiscard]] inline glm::vec4 EnvironmentLookup(const Vec3& angles) noexcept {
    /*
     * A level horizon needs just the original two coefficients. Leave the
     * other lanes zero so all fragments of the draw take the same short path.
     */
    if (angles.x_ == 0 && angles.z_ == 0) {
        return {std::cos(angles.y_), -std::sin(angles.y_), 0, 0};
    }
    const auto inverse = glm::conjugate(EnvironmentToWorld(angles));
    return {inverse.w, inverse.y, inverse.x, inverse.z};
}

}  // namespace XOS::Nerion::Detail
#endif
