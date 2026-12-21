/**
 * @file plane-part.h
 * @brief Carries an interval lying on a cutting plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PLANE_PART_H
#define TS_SOLID_CURVE_PLANE_PART_H

#include <array>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Stores both native and spatial endpoints of a coplanar interval.
 */
struct PlanePart {
    /**
     * @brief Ordered native parameter bounds.
     */
    glm::dvec2 range_;
    /**
     * @brief Positions on the original spline at those bounds.
     */
    std::array<glm::dvec3, 2> ends_;
};
}

#endif
