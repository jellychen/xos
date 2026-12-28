/**
 * @file hit.h
 * @brief Model-space picking results for the currently visible sculpt version.
 */

#ifndef TS_SCULPTER_SESSION_HIT_H
#define TS_SCULPTER_SESSION_HIT_H

#include "surface/face.h"

#include <glm/vec3.hpp>

namespace XOS::TS::Sculpter {

/**
 * @brief Nearest forward intersection. The face belongs to the queried topology.
 */
struct RayHit {
    /**
     * @brief Hit point and unit triangle normal following the face winding.
     */
    glm::dvec3 point_, normal_;

    /**
     * @brief Nonnegative distance in model units, independent of direction magnitude.
     */
    double distance_;

    /**
     * @brief Original polygon containing the selected triangle.
     */
    Surface::Face face_;
};

}

#endif
