/**
 * @file revolution.h
 * @brief Stores a placed surface of revolution and its exact generating curve.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_REVOLUTION_H
#define TS_SOLID_SURFACE_REVOLUTION_H

#include "solid/curve/curve.h"

#include <glm/mat4x4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Right-handed rotation of a profile about a unit axis before affine placement.
 */
struct Revolution {
    /**
     * @brief Native rational section.
     */
    Curve profile_;

    /**
     * @brief Center and unit direction of the rotation axis.
     */
    glm::dvec3 origin_{}, axis_{0., 0., 1.};

    /**
     * @brief Column-major affine map applied after the revolution.
     */
    glm::dmat4 transform_{1.};

    /**
     * @brief True for angle in U and profile in V.
     */
    bool swap_ = false;
};

}

#endif
