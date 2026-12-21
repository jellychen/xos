/**
 * @file cylinder.h
 * @brief Shares exact quarter-turn circle coordinates between STEP edges and wall patches.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_CYLINDER_H
#define TS_SOLID_SURFACE_CYLINDER_H

#include "plane.h"
#include "solid/curve/curve.h"

#include <cmath>
#include <numbers>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Checks the conical semi-angle limits used by the STEP geometry reader.
 * @param angle Signed angle in radians, positive for an increasing radius.
 * @return False for a cylinder, plane or nonfinite value.
 */
[[nodiscard]] inline bool ValidConeAngle(double angle) noexcept {
    return std::abs(angle) > 1e-12 && std::abs(angle) < std::numbers::pi / 2. - 1e-12;
}

/**
 * @brief Resolves an in-plane radial direction in a four-span rational circle.
 * @param frame Orthonormal circle frame.
 * @param point Point on the cylinder, possibly at a nonzero axial distance.
 * @return Parameter in [0,4) or no value on the axis.
 */
[[nodiscard]] std::optional<double> RimParameter(
    const PlaneForm&  frame,
    const glm::dvec3& point) noexcept;

/**
 * @brief Restricts a rational circle without converting angles to linear spline fractions.
 * @param frame Orthonormal frame at the center.
 * @param radius Positive radius in model units.
 * @param range Increasing interval of at most one turn, possibly through the seam at four.
 * @return Trimmed quadratic or failure.
 */
[[nodiscard]] std::optional<Curve>
RimCurve(const PlaneForm& frame, double radius, glm::dvec2 range);
}

}

#endif
