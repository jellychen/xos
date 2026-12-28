/**
 * @file projection.h
 * @brief Lay out signed axis endpoints independently of the world-space camera.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_GIZMO_PROJECTION_H
#define APP_SR3D_COMPONENTS_MODULE_GIZMO_PROJECTION_H

#include "../base/metrics.h"
#include "app/sr3d/event/basis.h"

#include <algorithm>
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Button diameter and maximum axis length in logical points.
 */
inline constexpr float kAxisTarget = 22;
inline constexpr float kAxisLength = (kGizmoSize - kAxisTarget) / 2;

/**
 * @brief Sort signed unit vectors from far to near. Equal radii make eye depth
 *        equivalent to distance order without subtracting large camera positions.
 * @param basis The same world-space basis used to place the renderer camera.
 * @return Back-to-front button indices, positive XYZ followed by negative XYZ on ties.
 */
[[nodiscard]] inline std::array<int, 6> AxisOrder(const CameraBasis& basis) noexcept {
    std::array<int, 6> order{0, 1, 2, 3, 4, 5};
    const auto         depth = [&basis](int index) {
        return index < 3 ? basis.eye_[index] : -basis.eye_[index - 3];
    };
    std::sort(order.begin(), order.end(), [depth](int a, int b) {
        const auto left  = depth(a);
        const auto right = depth(b);
        return left == right ? a < b : left < right;
    });
    return order;
}

/**
 * @brief Screen displacement of one positive endpoint. Negate for the opposite end.
 */
struct AxisOffset {
    /**
     * @brief Horizontal and downward distances from the widget center in points.
     */
    float x_;
    float y_;
};

/**
 * @brief Project endpoints directly so an axis can pass in front of another.
 * @param basis Orthonormal camera axes, shared with the renderer.
 * @return Positive X, Y and Z offsets for both the stems and the native buttons.
 */
[[nodiscard]] inline std::array<AxisOffset, 3> ProjectAxes(const CameraBasis& basis) noexcept {
    std::array<AxisOffset, 3> offsets;
    for (int i = 0; i < 3; ++i) {
        offsets[i] = {basis.right_[i] * kAxisLength, -basis.up_[i] * kAxisLength};
    }
    return offsets;
}

}

#endif
