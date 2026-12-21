/**
 * @file plane.h
 * @brief Stores an affine parameter plane.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_PLANE_H
#define TS_SOLID_SURFACE_PLANE_H

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Plane represented by its origin and two independent parameter directions.
 */
struct PlaneForm {
    /**
     * @brief Base point and constant U and V derivatives in model units.
     */
    glm::dvec3 origin_{}, du_{1., 0., 0.}, dv_{0., 1., 0.};
};

}

#endif
