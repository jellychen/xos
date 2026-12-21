/**
 * @file cube-texture-layer.cc
 * @brief Computes perspective rays for a cube texture stage at composition time.
 */

#include "cube-texture-layer.h"
#include "../post-effect.h"
#include "../../scene/camera/perspective.h"

#include <glm/gtc/quaternion.hpp>

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Pack the rotation and symmetric frustum used to reconstruct sky directions.
 * @param size Physical viewport used to calculate aspect ratio.
 * @param opacity Coverage contributed by the sky layer.
 * @return Values consumed by the cube texture shader.
 * @throws std::invalid_argument If the camera is missing a finite pose or frustum.
 */
std::array<float, 8> CubeTextureLayer::Controls(PixelSize size, float opacity) const {
    const auto      pose = camera_->Pose();
    const glm::vec3 direction{pose.forward_.x_, pose.forward_.y_, pose.forward_.z_};
    const float     lengthSquared = glm::dot(direction, direction);
    if (!(lengthSquared > 0) || !std::isfinite(lengthSquared)) {
        throw std::invalid_argument("CubeTexturePass needs a finite camera direction");
    }
    // Use the same roll and stable up axis as the SceneView.
    const glm::vec3 up{pose.up_.x_, pose.up_.y_, pose.up_.z_};
    const auto      rotation = glm::quatLookAtRH(direction / std::sqrt(lengthSquared), up);
    const auto      bounds   = camera_->Bounds(float(size.width_) / size.height_);
    const auto      near     = camera_->NearPlane();
    const auto      right    = bounds[1] / near;
    const auto      top      = bounds[3] / near;
    if (!std::isfinite(right) || !std::isfinite(top) || right <= 0 || top <= 0) {
        throw std::invalid_argument("CubeTexturePass needs a finite perspective projection");
    }
    return {
        float(PostEffect::CUBE_TEXTURE),
        opacity,
        right,
        top,
        rotation.x,
        rotation.y,
        rotation.z,
        rotation.w};
}

}  // namespace XOS::Nerion::Detail
