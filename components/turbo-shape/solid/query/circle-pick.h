/**
 * @file circle-pick.h
 * @brief Describes an oriented circular edge of an immutable solid.
 * @details C++20 adaptation of SolidCraft FacePicks. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_CIRCLE_PICK_H
#define TS_SOLID_QUERY_CIRCLE_PICK_H

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Circle and bounded arc in increasing edge parameter order.
 */
struct CirclePick {
    /**
     * @brief World center and unit axis for counterclockwise traversal.
     */
    glm::dvec3 center_, axis_;

    /**
     * @brief Positive radius in model units.
     */
    double radius_;

    /**
     * @brief Positions on the original curve at both parameter limits.
     */
    glm::dvec3 start_, end_;

    /**
     * @brief Positive sweep in radians, one full turn for a closed circle.
     */
    double angle_;
};

}

#endif
