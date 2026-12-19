/**
 * @file planar-projection.h
 * @brief Projects planar contours without introducing a dependency on a solid operator.
 */

#ifndef TS_TESSELLATION_PLANAR_PROJECTION_H
#define TS_TESSELLATION_PLANAR_PROJECTION_H

#include <array>
#include <cmath>

#include <glm/vec3.hpp>

namespace XOS::TS::Detail {

using Projected = std::array<double, 2>;

/**
 * @brief Chooses the projection with maximum area, resolving ties in coordinate order.
 * @param normal Nonzero plane normal.
 * @return Axis to omit during projection.
 */
[[nodiscard]] inline int ProjectionAxis(const glm::dvec3& normal) {
    const double x = std::abs(normal.x), y = std::abs(normal.y), z = std::abs(normal.z);
    return x >= y && x >= z ? 0 : (y >= z ? 1 : 2);
}

/**
 * @brief Retains cyclic coordinate order so that the omitted normal component gives the winding.
 * @param point Model-space position.
 * @param axis Axis returned by ProjectionAxis.
 * @return Two projected coordinates.
 */
[[nodiscard]] inline Projected Project2D(const glm::dvec3& point, int axis) {
    return {point[(axis + 1) % 3], point[(axis + 2) % 3]};
}

}

#endif
