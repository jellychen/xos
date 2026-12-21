/**
 * @file patch.h
 * @brief Constructs exact untrimmed patches and common analytic surfaces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_PATCH_H
#define TS_SOLID_CONSTRUCT_PATCH_H

#include "solid/surface/surface.h"

namespace XOS::TS::Solid {

/**
 * @brief Builds a sphere with longitude and latitude in radians.
 * @param radius Positive radius.
 * @param center Sphere center in world coordinates.
 * @return An exact sphere or an invalid surface.
 */
[[nodiscard]] Surface Sphere(double radius, const glm::dvec3& center = {});

/**
 * @brief Builds a torus around the positive Z axis.
 * @param major Centerline radius.
 * @param minor Tube radius, positive and smaller than major.
 * @param center Torus center.
 * @return Ring torus or an invalid surface.
 */
[[nodiscard]] Surface Torus(double major, double minor, const glm::dvec3& center = {});

/**
 * @brief Constructs a circular open cylinder along positive Z.
 * @param radius Cylinder radius.
 * @param height Positive extent in model units.
 * @return An uncapped cylindrical sheet.
 */
[[nodiscard]] Surface CylinderSide(double radius, double height);

/**
 * @brief Constructs an open cone or frustum along positive Z.
 * @param radius Base radius.
 * @param height Positive axial height.
 * @param topRadius Upper radius, zero for a point.
 * @return Uncapped conical sheet or invalid surface.
 */
[[nodiscard]] Surface ConeSide(double radius, double height, double topRadius = 0.);

/**
 * @brief Builds a polynomial Bezier patch from unweighted positions.
 * @param width Number of controls in U.
 * @param height Number of controls in V.
 * @param points Rows of positions, U varying fastest.
 * @return Tensor surface with both parameter domains from zero to one.
 */
[[nodiscard]] Surface Bezier(unsigned width, unsigned height, std::span<const glm::dvec3> points);

/**
 * @brief Joins compatible homogeneous profiles by linear interpolation.
 * @param first Profile at V equal to zero.
 * @param second Profile at V equal to one.
 * @return A ruled sheet with the native U range or an invalid surface.
 */
[[nodiscard]] Surface Ruled(const Curve& first, const Curve& second);

/**
 * @brief Sweeps a curve by a translation without approximating its shape.
 * @param profile Boundary at V equal to zero.
 * @param translation Nonzero vector from the first boundary to the second.
 * @return A tensor sheet, not a capped solid.
 */
[[nodiscard]] Surface Extrude(const Curve& profile, const glm::dvec3& translation);

/**
 * @brief Fills four compatible rational boundary curves using a Coons control net.
 * @param bottom V zero, running along positive U.
 * @param top V one, running along positive U.
 * @param left U zero, running along positive V.
 * @param right U one, running along positive V.
 * @return An exact boundary patch, or invalid surface for incompatible data.
 */
[[nodiscard]] Surface
Coons(const Curve& bottom, const Curve& top, const Curve& left, const Curve& right);

}

#endif
