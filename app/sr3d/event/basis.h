/**
 * @file basis.h
 * @brief Project the three world axes with a shared, pole-safe camera basis.
 */

#ifndef APP_SR3D_EVENT_BASIS_H
#define APP_SR3D_EVENT_BASIS_H

#include "camera.h"
#include <array>

namespace XOS::Sr3d::Detail {

/**
 * @brief Orthonormal directions in world coordinates, independent of the rendering API.
 */
struct CameraBasis {
    /** @brief World direction toward screen right. */
    std::array<float, 3> right_;
    /** @brief World direction toward screen top. */
    std::array<float, 3> up_;
    /** @brief Direction from the target toward the eye. */
    std::array<float, 3> eye_;
};

/**
 * @brief Derive screen axes from the azimuth and signed polar angle.
 * @param pose Camera orientation.
 * @return A unit frame with a defined roll even at a pole.
 */
[[nodiscard]] CameraBasis BasisFor(const OrbitPose& pose) noexcept;

/** @brief Align a unit outward normal and perpendicular sketch U direction to eye and right. */
[[nodiscard]] OrbitPose PlaneView(
    const std::array<float, 3>& normal, const std::array<float, 3>& right) noexcept;

/**
 * @brief Select a cardinal view, reversing an already facing direction.
 * @param pose Current view including its distance.
 * @param axis Signed axis number from one through three.
 * @return New orientation or the original pose for an invalid axis.
 */
[[nodiscard]] OrbitPose AxisView(const OrbitPose& pose, int axis) noexcept;

/**
 * @brief Resolve a named view even when the camera is already facing it.
 * @param pose Current target and zoom.
 * @param axis Signed world axis.
 * @return Canonical orientation or the unchanged pose for an invalid axis.
 */
[[nodiscard]] OrbitPose DirectionView(const OrbitPose& pose, int axis) noexcept;

}

#endif
