/**
 * @file revolve.h
 * @brief Constructs closed rotational sweeps from axial sections.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_REVOLVE_H
#define TS_SOLID_CONSTRUCT_REVOLVE_H

#include "solid/topo/rotation-axis.h"

#include <numbers>

namespace XOS::TS::Solid {

/**
 * @brief Turns an ordered polygon of nonnegative radii and signed heights.
 * @details The polygon closes automatically. A segment along the axis disappears
 * in a full turn. A partial turn receives two planar end faces.
 * @param profile Meridian in radius and height, in either winding.
 * @param angle Positive right-handed sweep in radians, at most one turn.
 * @param base Level-zero plane. U gives the first ray, U cross V gives the axis.
 * @return Verified solid or an empty handle on failure.
 */
[[nodiscard]] Body Revolve(
    std::span<const glm::dvec2> profile,
    double                      angle = 2. * std::numbers::pi,
    const PlaneForm&            base  = {});

/**
 * @brief Turns a planar sketch about a line in the sketch plane.
 * @details The sketch must stay on one side of the axis. Holes are supported
 * for partial turns, where the end faces connect their walls to the outer shell.
 * @param sketch Region in its own orthonormal frame.
 * @param axis World-space rotation axis with a nonzero direction.
 * @param angle Positive right-handed sweep in radians.
 * @return A single closed manifold or an empty handle on failure.
 */
[[nodiscard]] Body
Revolve(const Region& sketch, const RotationAxis& axis, double angle = 2. * std::numbers::pi);

/**
 * @brief Turns a closed chain of clamped rational curves in a meridian plane.
 * @param profile Spatial curves in contiguous loop order.
 * @param axis World-space rotation axis in the profile plane.
 * @param angle Positive right-handed sweep in radians.
 * @return Oriented curved solid or an empty handle if closure cannot be certified.
 */
[[nodiscard]] Body Revolve(
    std::span<const Curve> profile,
    const RotationAxis&    axis,
    double                 angle = 2. * std::numbers::pi);

}
#endif
