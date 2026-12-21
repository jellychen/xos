/**
 * @file spatial-arc.h
 * @brief Keeps the analytic orientation and native angles of a placed arc.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_SPATIAL_ARC_H
#define TS_SOLID_CURVE_SPATIAL_ARC_H

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Circular arc traversed about an oriented unit axis.
 */
struct SpatialArc {
    /**
     * @brief World-space center, unit axis and unit zero-angle direction.
     */
    glm::dvec3 center_, axis_, reference_;

    /**
     * @brief Radius in model units and increasing endpoint angles in radians.
     */
    double radius_, start_, end_;
};

}

#endif
