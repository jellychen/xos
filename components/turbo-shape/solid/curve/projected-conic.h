/**
 * @file projected-conic.h
 * @brief Encodes the three poles and shoulder parameter of a rational conic.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_PROJECTED_CONIC_H
#define TS_SOLID_CURVE_PROJECTED_CONIC_H

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Describes one quadratic image with unit endpoint weights.
 */
struct ProjectedConic {
    /**
     * @brief First point, middle pole and last point in the projection plane.
     */
    glm::dvec2 start_, apex_, end_;
    /**
     * @brief Shoulder parameter equal to weight divided by one plus weight.
     */
    double rho_;
};
}

#endif
