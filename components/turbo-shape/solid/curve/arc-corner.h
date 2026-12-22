/**
 * @file arc-corner.h
 * @brief Shares the quadratic conic tangent intersection used in curve and surface creation.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_ARC_CORNER_H
#define TS_SOLID_CURVE_ARC_CORNER_H

#include <cmath>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {
namespace Detail {

/**
 * @brief Obtains the control vertex at the intersection of two endpoint tangents.
 * @param a First endpoint.
 * @param u First tangent.
 * @param b Second endpoint.
 * @param v Second tangent.
 * @return Averaged line feet or the chord midpoint for nearly parallel lines.
 */
[[nodiscard]] inline glm::dvec3
ArcCorner(glm::dvec3 a, glm::dvec3 u, glm::dvec3 b, glm::dvec3 v) noexcept {
    u               = u * (1. / glm::length(u));
    v               = v * (1. / glm::length(v));
    const double uu = glm::dot(u, u), uv = glm::dot(u, v), vv = glm::dot(v, v);
    const double p = glm::dot(u, b - a), q = glm::dot(v, b - a);
    const double det = uu * vv - uv * uv;
    if (std::abs(det) < 1.e-12) {
        return .5 * a + .5 * b;
    }
    const double t = (p * vv - q * uv) / det, s = (p * uv - q * uu) / det;
    return .5 * (a + t * u) + .5 * (b + s * v);
}

}

}

#endif
