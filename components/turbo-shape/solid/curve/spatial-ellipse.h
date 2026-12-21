/**
 * @file spatial-ellipse.h
 * @brief Defines an analytic ellipse in an orthonormal sketch plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_SPATIAL_ELLIPSE_H
#define TS_SOLID_CURVE_SPATIAL_ELLIPSE_H

#include "solid/surface/plane.h"

#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief World ellipse with native angular parameter and two independent positive semiaxes.
 */
struct SpatialEllipse {
    /**
     * @brief Center and unit coordinate axes.
     */
    PlaneForm frame_;

    /**
     * @brief Radii along the local x and y axes.
     */
    glm::dvec2 radii_;
};

}

#endif
