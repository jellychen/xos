/**
 * @file environment-box.cc
 * @brief Validate reflection bounds before any camera records scene lighting.
 */

#include "environment-box.h"
#include "../scene.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {
namespace {

/**
 * @brief Check one projection axis, including the float extent used by the shaders.
 * @param minimum Inclusive lower face of the box.
 * @param maximum Inclusive upper face of the box.
 * @param origin Capture coordinate that must lie strictly between the faces.
 * @return True when the axis is finite, ordered and contains the capture point.
 */
[[nodiscard]] bool ContainsCapture(float minimum, float maximum, float origin) noexcept {
    return minimum < origin && origin < maximum && std::isfinite(maximum - minimum);
}

}  // namespace

/**
 * @brief Configure local environment reflections, preserving the current box on validation failure.
 * @param box Room bounds and capture point, or std::nullopt for distant lighting.
 * @throws std::invalid_argument If the box or capture point cannot be projected.
 */
void Scene::SetEnvironmentBox(const std::optional<EnvironmentBox>& box) {
    if (box) {
        const auto& low    = box->minimum_;
        const auto& high   = box->maximum_;
        const auto& origin = box->capture_position_;
        // A capture on or beyond a face cannot represent a ray leaving the room.
        if (!ContainsCapture(low.x_, high.x_, origin.x_) ||
            !ContainsCapture(low.y_, high.y_, origin.y_) ||
            !ContainsCapture(low.z_, high.z_, origin.z_)) {
            throw std::invalid_argument(
                "Environment box requires finite bounds around the capture");
        }
    }
    environment_box_ = box;
}

}  // namespace XOS::Nerion
