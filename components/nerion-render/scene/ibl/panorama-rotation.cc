/**
 * @file panorama-rotation.cc
 * @brief Convert axis-angle and quaternion inputs only when a panorama orientation is edited.
 */

#include "panorama-rotation.h"
#include "rotation.h"

#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/euler_angles.hpp>

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Extract intrinsic angles from a normalized local-to-world orientation.
 * @param orientation Unit quaternion in double precision to retain small tilts near the poles.
 * @param order Intrinsic order for the resulting angles.
 * @return Radians stored by axis, independent of the order used by the extraction function.
 */
[[nodiscard]] PanoramaRotation Extract(const glm::dquat& orientation, EulerOrder order) noexcept {
    /*
     * GLM returns angles in product order. Assign them to their named axes so subsequent
     * edits to a single component have the same meaning in every order.
     */
    const auto matrix = glm::mat4_cast(orientation);
    double     x, y, z;
    switch (order) {
    case EulerOrder::XZY: glm::extractEulerAngleXZY(matrix, x, z, y); break;
    case EulerOrder::YXZ: glm::extractEulerAngleYXZ(matrix, y, x, z); break;
    case EulerOrder::YZX: glm::extractEulerAngleYZX(matrix, y, z, x); break;
    case EulerOrder::ZXY: glm::extractEulerAngleZXY(matrix, z, x, y); break;
    case EulerOrder::ZYX: glm::extractEulerAngleZYX(matrix, z, y, x); break;
    default:              glm::extractEulerAngleXYZ(matrix, x, y, z); break;
    }
    return {static_cast<float>(x), static_cast<float>(y), static_cast<float>(z), order};
}

}  // namespace

/**
 * @brief Normalize a world-space axis before replacing the panorama orientation.
 * @param axis Nonzero rotation axis.
 * @param radians Signed right-handed angle.
 * @return The updated orientation.
 * @throws std::invalid_argument If the axis is zero or any input is nonfinite.
 */
PanoramaRotation& PanoramaRotation::SetFromAxisAngle(const Vec3& axis, float radians) {
    /*
     * Widen before measuring the length so every finite nonzero float axis can be used.
     */
    const glm::dvec3 direction{axis.x_, axis.y_, axis.z_};
    const double     length = glm::length(direction);
    if (!(length > 0) || !std::isfinite(length) || !std::isfinite(radians)) {
        throw std::invalid_argument("Panorama rotation requires a finite angle and a nonzero axis");
    }
    return *this = Extract(glm::angleAxis(double(radians), direction / length), order_);
}

/**
 * @brief Normalize an application quaternion and convert it to the current order.
 * @param xyzw Rotation in the same component order as Object3D::quaternion_.
 * @return The updated orientation.
 * @throws std::invalid_argument If the rotation has zero magnitude or a nonfinite component.
 */
PanoramaRotation& PanoramaRotation::SetFromQuaternion(const std::array<float, 4>& xyzw) {
    /*
     * GLM constructs quaternions with the scalar first. Validate before touching any axis.
     */
    const glm::dquat orientation{xyzw[3], xyzw[0], xyzw[1], xyzw[2]};
    const double     length = glm::length(orientation);
    if (!(length > 0) || !std::isfinite(length)) {
        throw std::invalid_argument("Panorama rotation requires a finite nonzero quaternion");
    }
    return *this = Extract(orientation / length, order_);
}

/**
 * @brief Express the existing world orientation in a different Euler order.
 * @param order Target intrinsic axis order.
 * @return This orientation, preserving unwrapped angles when the order is already correct.
 */
PanoramaRotation& PanoramaRotation::Reorder(EulerOrder order) noexcept {
    if (order != order_) {
        /*
         * Normalize after widening so the extraction matrix remains orthogonal at a pole.
         */
        const glm::dquat orientation{Detail::EnvironmentToWorld(*this)};
        *this = Extract(glm::normalize(orientation), order);
    }
    return *this;
}

}  // namespace XOS::Nerion
