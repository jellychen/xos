/**
 * @file roll.h
 * @brief Bounds analytic rolling patches by their incident section planes.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_ROLL_H
#define TS_SOLID_BLEND_ROLL_H

#include "solid/surface/surface.h"

#include <array>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Trims an exact circular cylinder along its generators against two end planes.
 * @param first Start and end points on the first contact rail.
 * @param planes Cutting plane normals at those contacts.
 * @param a Radial unit direction at the first rail.
 * @param b Radial unit direction at the second rail.
 * @param radius Rolling radius.
 * @return A regular tensor sheet with U following the round or an invalid surface.
 */
[[nodiscard]] Surface Roll(
    const std::array<glm::dvec3, 2>& first,
    const std::array<glm::dvec3, 2>& planes,
    glm::dvec3                       a,
    glm::dvec3                       b,
    double                           radius);

/**
 * @brief Closes three orthogonal equal rounds with a rational spherical octant.
 * @param center Rolling center.
 * @param rays Three ordered axis vectors scaled by the radius.
 * @return A sphere patch whose last row collapses to a single pole.
 */
[[nodiscard]] Surface Octant(glm::dvec3 center, const std::array<glm::dvec3, 3>& rays);

}

#endif
