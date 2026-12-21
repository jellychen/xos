/**
 * @file loft.h
 * @brief Builds section-interpolating surfaces, capped lofts, pointed and tangent ends.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_LOFT_H
#define TS_SOLID_CONSTRUCT_LOFT_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Interpolates compatible open or closed curves in the V direction.
 * @param sections Borrowed curves sharing one clamped U basis.
 * @param degree Degree across the sections, one to three, limited by their count.
 * @return Tensor surface or an empty handle for singular interpolation.
 */
[[nodiscard]] Surface LoftSurface(std::span<const Curve> sections, unsigned degree = 3);

/**
 * @brief Connects planar curve chains into one capped solid.
 * @details Start each loop at the corresponding landmark. Give the exterior first
 * and the same ordered holes at every section. All inputs are borrowed for the call.
 * @param sections Two or more sections with matching span counts per loop.
 * @param degree Longitudinal degree from one to three, limited by section count.
 * @param alignCircleSeams Align complete parallel circles to the preceding seam.
 * @return Validated body or failure when a wall cannot be certified.
 */
[[nodiscard]] Body Loft(
    std::span<const std::vector<Curve>> sections,
    unsigned                            degree           = 3,
    bool                                alignCircleSeams = true);

/**
 * @brief Interpolates corresponding vertices of polygonal regions, including holes.
 * @param sections Borrowed sketch sequence, first vertex of each loop sets the seam.
 * @param degree Requested degree from one to three.
 * @return Closed solid or a failure handle.
 */
[[nodiscard]] Body Loft(std::span<const Region> sections, unsigned degree = 3);

/**
 * @brief Closes a single profile at an isolated pole.
 * @param section Borrowed planar chain without holes.
 * @param apex World point off the profile plane.
 * @param tangent Use quarter-ellipse meridians ending tangent to the apex plane.
 * @return Validated single shell or failure.
 */
[[nodiscard]] Body
LoftToPoint(std::span<const Curve> section, const glm::dvec3& apex, bool tangent = false);

/**
 * @brief Makes a pointed or domed solid from a polygonal sketch without holes.
 * @param section Borrowed base region.
 * @param apex World point off its plane.
 * @param tangent Select a tangent dome instead of straight rulings.
 * @return Validated single shell or failure.
 */
[[nodiscard]] Body LoftToPoint(const Region& section, const glm::dvec3& apex, bool tangent = false);

/**
 * @brief Closes a sequence of planar sections at an explicitly parameterized point.
 * @param sections Two or more matching closed chains without holes.
 * @param apex Final world-space pole off the first section plane.
 * @param parameters Strictly increasing stations from zero through one, including the pole.
 * @return Validated loft with a single vertex at the tip, or failure.
 */
[[nodiscard]] Body LoftToPoint(
    std::span<const std::vector<Curve>> sections,
    const glm::dvec3&                   apex,
    std::span<const double>             parameters);

}

#endif
