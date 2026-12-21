/**
 * @file box-frame.h
 * @brief Shared arithmetic for oriented curve and surface control boxes.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_BOX_FRAME_H
#define TS_SOLID_QUERY_BOX_FRAME_H

#include <array>
#include <cmath>
#include <limits>
#include <span>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid::Detail::Box {
using Point = glm::dvec3;
using Frame = std::array<Point, 3>;

/**
 * @brief Computes the six terms in smgu_Determinant3Vectors order.
 * @param a First vector.
 * @param b Second vector.
 * @param c Third vector.
 * @return Signed determinant.
 */
inline double Determinant(Point a, Point b, Point c) noexcept {
    return a.x * b.y * c.z - a.x * b.z * c.y + a.y * b.z * c.x - a.y * b.x * c.z + a.z * b.x * c.y -
           a.z * b.y * c.x;
}

/**
 * @brief Unitizes a nonzero frame axis without changing unit vectors.
 * @param p Axis direction.
 * @return Normalized vector.
 */
inline Point Unit(Point p) noexcept {
    const double length = glm::dot(p, p);
    return std::abs(length - 1.) > 1.e-24 ? p / std::sqrt(length) : p;
}

/**
 * @brief Forms the SMLib orthogonal frame using a second direction as a hint.
 * @param x First direction.
 * @param hint Candidate in-plane direction.
 * @return Unit axes with the Cartesian fallback for a singular first direction.
 */
inline Frame MakeFrame(Point x, Point hint) noexcept {
    if (glm::dot(x, x) <= 1.e-24) {
        return {Point(1., 0., 0.), Point(0., 1., 0.), Point(0., 0., 1.)};
    }
    x      = Unit(x);
    auto z = glm::cross(x, hint);
    if (glm::dot(z, z) <= 1.e-24) {
        z = glm::cross(x, Point(0., 1., 0.));
        if (glm::dot(z, z) < 1.e-24) {
            z = glm::cross(x, Point(0., 0., 1.));
        }
    }
    z = Unit(z);
    return {x, Unit(glm::cross(z, x)), z};
}

/**
 * @brief Projects the controls into a candidate frame by Cramer's rule.
 * @param poles Cartesian controls.
 * @param axes Candidate directions.
 * @param low Minimum projected coordinates.
 * @param high Maximum projected coordinates.
 * @return Volume before tolerance expansion.
 */
inline double
Bounds(std::span<const Point> poles, const Frame& axes, Point& low, Point& high) noexcept {
    const auto& [x, y, z] = axes;
    const double det      = Determinant(x, y, z);
    low                   = Point(std::numeric_limits<double>::max());
    high                  = -low;
    for (const auto& p : poles) {
        const Point q(
            Determinant(p, y, z) / det, Determinant(x, p, z) / det, Determinant(x, y, p) / det);
        low  = glm::min(low, q);
        high = glm::max(high, q);
    }
    const auto span = high - low;
    return span.x * span.y * span.z * glm::dot(x, glm::cross(y, z));
}

}
#endif
