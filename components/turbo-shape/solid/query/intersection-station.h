/**
 * @file intersection-station.h
 * @brief Describes one corrected sample of a two-surface intersection.
 */

#ifndef TS_SOLID_QUERY_INTERSECTION_STATION_H
#define TS_SOLID_QUERY_INTERSECTION_STATION_H

#include <array>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Model and surface coordinates differentiated with respect to one trace parameter.
 */
struct IntersectionStation {
    /**
     * @brief Accumulated parameter, position and spatial derivative.
     */
    double     parameter_{};
    glm::dvec3 point_{}, tangent_{};

    /**
     * @brief Ordered support coordinates and parameter derivatives.
     */
    std::array<glm::dvec2, 2> uv_{}, velocity_{};

    /**
     * @brief Measured model deviation and angle between tangent planes in radians.
     */
    double deviation_{}, angle_{};
};

}

#endif
