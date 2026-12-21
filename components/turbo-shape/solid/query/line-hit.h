/**
 * @file line-hit.h
 * @brief Describes an isolated meeting or endpoint on an oriented line.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_LINE_HIT_H
#define TS_SOLID_QUERY_LINE_HIT_H

#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief A point on an oriented infinite line and its native surface coordinates.
 */
struct LineHit {
    /**
     * @brief Signed world distance along the unit direction, UV and position on the line.
     */
    double     parameter_;
    glm::dvec2 uv_;
    glm::dvec3 point_;

    /**
     * @brief Separation between the line and the support evaluated at the returned UV.
     */
    double deviation_ = 0.;
};

}

#endif
