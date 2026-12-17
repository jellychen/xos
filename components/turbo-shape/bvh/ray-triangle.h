/**
 * @file ray-triangle.h
 * @brief Shared two-sided ray test used by BVH queries and surface projection.
 */

#ifndef TS_BVH_RAY_TRIANGLE_H
#define TS_BVH_RAY_TRIANGLE_H

#include <limits>

#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

/**
 * @brief Intersects a two-sided triangle with a ray, including boundary hits.
 * @param origin Origin in model coordinates.
 * @param direction Direction in model coordinates.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 * @return First nonnegative parameter or infinity for a miss.
 */
inline double RayTriangle(
    const glm::dvec3& origin,
    const glm::dvec3& direction,
    const glm::dvec3& a,
    const glm::dvec3& b,
    const glm::dvec3& c) {
    /*
     * Sentinel for a ray with no intersection.
     */
    constexpr double kMiss = std::numeric_limits<double>::infinity();
    const glm::dvec3 e = b - a, f = c - a, h = glm::cross(direction, f);
    const double     det = glm::dot(e, h);
    if (det == 0) {
        return kMiss;
    }
    const auto   s = origin - a;
    const double u = glm::dot(s, h) / det;
    if (u < 0 || u > 1) {
        return kMiss;
    }
    const auto   q = glm::cross(s, e);
    const double v = glm::dot(direction, q) / det;
    if (v < 0 || u + v > 1) {
        return kMiss;
    }
    const double t = glm::dot(f, q) / det;
    return t >= 0 ? t : kMiss;
}

}

#endif
