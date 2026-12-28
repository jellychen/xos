/**
 * @file pose-reset.h
 * @brief Compute reversible reset values independently of the live scene.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_POSE_RESET_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_POSE_RESET_H

#include "app/sr3d/event/transform.h"
#include "app/sr3d/historical/items/transform.h"
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>
#include <algorithm>
#include <cmath>
#include <optional>

namespace XOS::Sr3d::Detail {

/** @brief Avoid repeated moves for group centers that already read as zero in millimeters. */
[[nodiscard]] inline float CenterOffset(float center) noexcept {
    return std::abs(center) < .0005f ? 0.f : center;
}

/**
 * @brief Keep assembly offsets when a group pivot is supplied, otherwise reset the root.
 * @param pose Staged copy. Only commit it after every member has been validated.
 * @param target User-selected row or all channels.
 * @param pivot Group center in world coordinates after clearing the requested channels.
 * @return Whether all resulting components are representable.
 */
[[nodiscard]] inline bool ResetPose(
    SavedTransform&                 pose,
    TransformReset::Target          target,
    const std::optional<glm::vec3>& pivot) {
    using Target   = TransformReset::Target;
    const bool all = target == Target::ALL;
    if (all || target == Target::POSITION) {
        for (int axis = 0; axis < 3; ++axis) {
            pose.position_[axis] = pivot ? pose.position_[axis] - (*pivot)[axis] : 0.f;
            if (!std::isfinite(pose.position_[axis])) {
                return false;
            }
        }
    }
    if (all || target == Target::ROTATION) {
        pose.rotation_.fill(0);
    }
    if (all || target == Target::SCALE) {
        pose.scale_.fill(1);
        // World scaling can factor shear into the child. Keep the original import basis.
        const auto      residual = glm::make_mat4(pose.residual_.data());
        const glm::mat4 identity{1};
        if (residual != identity) {
            if (pose.child_) {
                const auto intrinsic = glm::inverse(residual) * glm::make_mat4(pose.child_->data());
                std::copy_n(glm::value_ptr(intrinsic), 16, pose.child_->data());
                if (!std::ranges::all_of(
                        *pose.child_, [](float value) { return std::isfinite(value); })) {
                    return false;
                }
            }
            std::copy_n(glm::value_ptr(identity), 16, pose.residual_.data());
        }
    }
    return true;
}

}
#endif
