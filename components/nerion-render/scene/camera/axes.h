/**
 * @file axes.h
 * @brief Build a common roll-aware frame for stereo eyes and frustum guides.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_AXES_H
#define NXR_RENDER_SCENE_CAMERA_AXES_H

#include "pose.h"

#include <glm/geometric.hpp>
#include <glm/mat3x3.hpp>

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Orthonormalize the resolved camera axes before offsetting any world position.
 * @param pose Mounted world pose with a potentially non-unit viewing direction.
 * @return Unit right, up and forward vectors as columns.
 * @throws std::invalid_argument If the pose cannot establish a finite frame.
 */
[[nodiscard]] inline glm::mat3 CameraAxes(const CameraPose& pose) {
    const glm::dvec3 aim{pose.forward_.x_, pose.forward_.y_, pose.forward_.z_};
    const glm::dvec3 up{pose.up_.x_, pose.up_.y_, pose.up_.z_};
    const auto       side   = glm::cross(aim, up);
    const double     length = glm::length(side);
    /*
     * The cross product also vanishes when the target coincides with the
     * camera. Use double precision so tiny but valid directions survive.
     */
    if (!(length > 0) || !std::isfinite(length) || !std::isfinite(pose.eye_.x_) ||
        !std::isfinite(pose.eye_.y_) || !std::isfinite(pose.eye_.z_)) {
        throw std::invalid_argument("Camera requires a finite eye and independent axes");
    }
    const glm::vec3 right{side / length};
    const glm::vec3 forward{glm::normalize(aim)};
    return {right, glm::cross(right, forward), forward};
}

}  // namespace XOS::Nerion::Detail
#endif
