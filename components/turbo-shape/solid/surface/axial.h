/**
 * @file axial.h
 * @brief Defines analytic surfaces in a local orthonormal frame.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_AXIAL_H
#define TS_SOLID_SURFACE_AXIAL_H

#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Exact circular profiles with a longitude in radians.
 */
enum class AxialKind {
    /**
     * @brief Linear radius along the height, including cylinders and cones.
     */
    LINEAR,
    /**
     * @brief Sphere with latitude as the second coordinate.
     */
    SPHERE,
    /**
     * @brief Ring torus with tube angle as the second coordinate.
     */
    TORUS
};

/**
 * @brief Analytic primitive with angle about the positive local Z axis in U.
 */
struct AxialForm {
    /**
     * @brief Profile law and radius at height zero, or major radius of a torus.
     */
    AxialKind kind_   = AxialKind::SPHERE;
    double    radius_ = 1.;

    /**
     * @brief Tip radius for a linear profile or tube radius for a torus.
     */
    double end_radius_ = 0.;

    /**
     * @brief Positive axial extent for a linear profile.
     */
    double height_ = 1.;

    /**
     * @brief Center or base center, first radial direction and axis of symmetry.
     */
    glm::dvec3 origin_{}, x_{1., 0., 0.}, z_{0., 0., 1.};
};

}

#endif
