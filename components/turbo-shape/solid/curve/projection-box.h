/**
 * @file projection-box.h
 * @brief Axis-aligned and oriented Bezier enclosures for a point query.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PROJECTION_BOX_H
#define TS_SOLID_CURVE_PROJECTION_BOX_H

#include <span>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/vec4.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Bounds retained for a single point query.
 */
struct ProjectionBox {
    /**
     * @brief Cartesian control bounds.
     */
    glm::dvec3 low_, high_;
    /**
     * @brief Distance to the oriented control box before tolerance subtraction.
     */
    double distance_;
};

/**
 * @brief Computes both control boxes without retaining the Bezier polygon.
 * @param poles Homogeneous leaf controls in increasing parameter order.
 * @param range Native interval.
 * @param target World query point.
 * @return Cartesian bounds and distance to the oriented control box.
 */
[[nodiscard]] ProjectionBox
BoundProjection(std::span<const glm::dvec4> poles, glm::dvec2 range, glm::dvec3 target) noexcept;

}
#endif
