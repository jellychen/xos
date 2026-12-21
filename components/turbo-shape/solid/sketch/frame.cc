/**
 * @file frame.cc
 * @brief Maps sketch coordinates and circle constraints into world space.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "frame.h"

#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Returns the oriented normal of an orthonormal sketch plane.
 * @param plane Local frame.
 * @return World normal in the order of the plane axes.
 */
glm::dvec3 PlaneNormal(const PlaneForm& plane) noexcept {
    return glm::cross(plane.du_, plane.dv_);
}

/**
 * @brief Maps local coordinates into the sketch plane.
 * @param plane Sketch frame.
 * @param uv Local point.
 * @return World position at zero height.
 */
glm::dvec3 PlanePoint(const PlaneForm& plane, glm::dvec2 uv) noexcept {
    return plane.origin_ + plane.du_ * uv.x + plane.dv_ * uv.y;
}

/**
 * @brief Compares plane supports independently of orientation.
 * @param a First orthonormal plane.
 * @param b Second orthonormal plane.
 * @return True for parallel normals within 1e-9 and separation at most 1e-6.
 */
bool SamePlane(const PlaneForm& a, const PlaneForm& b) noexcept {
    const auto n = PlaneNormal(a), m = PlaneNormal(b);
    return std::abs(glm::dot(n, n) - 1.) <= 1.e-9 && std::abs(glm::dot(m, m) - 1.) <= 1.e-9 &&
           glm::length(glm::cross(n, m)) < 1.e-9 &&
           std::abs(glm::dot(a.origin_ - b.origin_, m)) <= 1.e-6;
}

/**
 * @brief Samples a circle on an orthonormal sketch frame.
 * @param frame Frame centered on the circle.
 * @param radius Radius in model units.
 * @param start First polar angle in radians.
 * @return Three points in positive order.
 */
CircleSamples CirclePoints(const PlaneForm& frame, double radius, double start) noexcept {
    /*
     * The sine of one third turn generates both remaining samples by symmetry.
     */
    constexpr double kSin = std::numbers::sqrt3 * .5;
    const glm::dvec2 u(radius * std::cos(start), radius * std::sin(start)), v(-u.y, u.x);
    return {
        PlanePoint(frame, u),
        PlanePoint(frame, -.5 * u + kSin * v),
        PlanePoint(frame, -.5 * u - kSin * v)};
}

/**
 * @brief Reconstructs the three points defining the supporting circle of a sketch arc.
 * @param center Local circle center.
 * @param start First local point.
 * @param plane Orthonormal sketch frame.
 * @return World samples beginning at the supplied point.
 */
CircleSamples
ArcCirclePoints(glm::dvec2 center, glm::dvec2 start, const PlaneForm& plane) noexcept {
    constexpr double kSin = std::numbers::sqrt3 * .5;
    const auto       u = start - center, base = center - .5 * u;
    const glm::dvec2 delta(-kSin * u.y, kSin * u.x);
    return {
        PlanePoint(plane, start), PlanePoint(plane, base + delta), PlanePoint(plane, base - delta)};
}

}
