/**
 * @file nearest.h
 * @brief Shared double-precision projections for triangle queries and distance fields.
 */

#ifndef TS_BASE_MATH_NEAREST_H
#define TS_BASE_MATH_NEAREST_H

#include <algorithm>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Math::Nearest {
using Vec = glm::dvec3;

/**
 * @brief Computes the squared Euclidean length of a vector.
 * @param v Second parameter coordinate.
 * @return Squared.
 */
inline double Squared(const Vec& v) {
    return glm::dot(v, v);
}

/**
 * @brief Projects a query onto the closed segment including both endpoints.
 * @param p Sample or position in model space.
 * @param a First operand.
 * @param b Second operand.
 * @return On segment.
 */
inline Vec OnSegment(const Vec& p, const Vec& a, const Vec& b) {
    Vec          edge = b - a;
    const double d    = Squared(edge);
    return d > 0 ? a + edge * std::clamp(glm::dot(p - a, edge) / d, 0.0, 1.0) : a;
}

/**
 * @brief Finds the closest point on the triangle or its boundary.
 * @param p Sample or position in model space.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 * @return On triangle.
 */
inline Vec OnTriangle(const Vec& p, const Vec& a, const Vec& b, const Vec& c) {
    const Vec    n    = glm::cross(b - a, c - a);
    const double area = Squared(n);
    if (area > 0 && glm::dot(n, glm::cross(b - a, p - a)) >= 0 &&
        glm::dot(n, glm::cross(c - b, p - b)) >= 0 && glm::dot(n, glm::cross(a - c, p - c)) >= 0) {
        return p - n * (glm::dot(n, p - a) / area);
    }
    auto nearest = OnSegment(p, a, b);
    for (const auto& q : {OnSegment(p, b, c), OnSegment(p, c, a)}) {
        if (Squared(q - p) < Squared(nearest - p)) {
            nearest = q;
        }
    }

    return nearest;
}

}

#endif
