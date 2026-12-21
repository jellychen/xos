/**
 * @file circular-arc.h
 * @brief Describes a signed planar sweep around a circle.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_CIRCULAR_ARC_H
#define TS_SOLID_CURVE_CIRCULAR_ARC_H

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Defines a circular segment in sketch coordinates.
 */
struct CircularArc {
    /**
     * @brief Center in the source frame.
     */
    glm::dvec2 center_;
    /**
     * @brief Positive radius followed by start and signed sweep in radians.
     */
    double radius_, start_, sweep_;
};
}

#endif
