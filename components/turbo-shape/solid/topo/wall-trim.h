/**
 * @file wall-trim.h
 * @brief Links spatial trims to angular and axial coordinates of a periodic wall.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_WALL_TRIM_H
#define TS_SOLID_TOPO_WALL_TRIM_H

#include "boundary.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Non-grid edge roles of a monotone cylindrical profile.
 */
inline constexpr unsigned char kProfileBase = 5, kProfileArc = 6, kProfileRise = 7;

/**
 * @brief Selects an unused seam and verifies a conical or cylindrical trim.
 * @param shell Candidate incidence with complete spatial edges.
 * @param geometry Mutable trim tables under construction.
 * @param face Linear axial support with positive radii at both rims.
 * @param resolution Geometric roundoff allowance.
 * @return True for a four-sided wall or a verified cylindrical profile.
 */
[[nodiscard]] bool
BindWall(Boundary& shell, TrimGeometry& geometry, unsigned face, double resolution);

/**
 * @brief Verifies a directed arc at the base of a local cylinder.
 * @param curve Candidate rim.
 * @param wall Cylinder with seam outside the arc.
 * @param forward Expected angular direction.
 * @param resolution Axial clearance.
 * @param gap Largest certified radial gap.
 * @return True for a monotone subarc.
 */
[[nodiscard]] bool
CheckRim(const Curve& curve, const AxialForm& wall, bool forward, double resolution, double& gap);

/**
 * @brief Projects a spatial boundary point to a verified wall.
 * @param wall Rephased analytic surface.
 * @param point Spatial edge sample in model units.
 * @param side Lower or upper rim, then left or right rail.
 * @return Longitude in radians and height in model units.
 */
[[nodiscard]] glm::dvec2
WallUV(const AxialForm& wall, const glm::dvec3& point, unsigned side) noexcept;

}

#endif
