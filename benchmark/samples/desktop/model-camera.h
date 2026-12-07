/**
 * @file model-camera.h
 * @brief Frame an arbitrary-size imported model in the native test host.
 */

#ifndef NXR_SAMPLES_DESKTOP_MODEL_CAMERA_H
#define NXR_SAMPLES_DESKTOP_MODEL_CAMERA_H

#include "nerion/scene/camera/perspective.h"
#include "nerion/scene/scene-bounds.h"

#include <algorithm>
#include <cmath>

namespace XOS::Nerion::sample {

/**
 * @brief Compute a test camera from the static geometry bounds after authored transforms.
 */
[[nodiscard]] inline PerspectiveCamera FitModelCamera(const Object3D& root) {
    const auto bounds = SceneBounds::From(root);
    if (!bounds) {
        return PerspectiveCamera{};
    }
    const auto [minimum, maximum] = *bounds;
    const Vec3 center{
        (minimum.x_ + maximum.x_) * 0.5f,
        (minimum.y_ + maximum.y_) * 0.5f,
        (minimum.z_ + maximum.z_) * 0.5f};
    const float span = std::max(
        std::hypot(maximum.x_ - minimum.x_, maximum.y_ - minimum.y_, maximum.z_ - minimum.z_),
        1e-4f);
    PerspectiveCamera camera{40, span * 0.01f, span * 8};
    camera.position_.Set(
        center.x_ + span * 0.37f, center.y_ + span * 0.24f, center.z_ + span * 1.35f);
    camera.LookAt(center.x_, center.y_, center.z_);
    return camera;
}

}  // namespace XOS::Nerion::sample
#endif
