/**
 * @file extrude.h
 * @brief Builds closed straight, oblique and drafted extrusions.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_EXTRUDE_H
#define TS_SOLID_CONSTRUCT_EXTRUDE_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Translates an ordered planar profile and closes both ends.
 * @details Supply the exterior first, then complete through-hole loops. The direction
 * is normalized. Positive draft angles shrink the material as in SolidCore sweep::extrude.
 * Draft requires a perpendicular sweep and tangent joins at circular corners.
 * @param profile Borrowed line, arc and clamped spline segments, closed end to start.
 * @param direction World-space direction with a nonzero normal component.
 * @param distance Positive model-space travel along the normalized direction.
 * @param draft Inward wall angle in radians. Zero preserves every profile curve.
 * @return Immutable single shell or a failure handle. No input storage is retained.
 */
[[nodiscard]] Body Extrude(
    std::span<const Curve> profile,
    const glm::dvec3&      direction,
    double                 distance,
    double                 draft = 0.);

/**
 * @brief Extrudes one closed curve chain with optional holes by a displacement.
 * @param profile Borrowed spatial curves in loop order.
 * @param translation World displacement from the first cap to the second.
 * @return Closed solid or a failure handle.
 */
[[nodiscard]] Body Extrude(std::span<const Curve> profile, const glm::dvec3& translation);

/**
 * @brief Makes a perpendicular or oblique prism from a planar region.
 * @param region Sketch with optional through holes.
 * @param translation World displacement, transverse to the sketch.
 * @return Validated prism or failure.
 */
[[nodiscard]] Body Extrude(const Region& region, const glm::dvec3& translation);

/**
 * @brief Offsets polygon walls along the signed sketch normal with mitered corners.
 * @param region Exterior and through holes in the sketch frame.
 * @param height Signed perpendicular displacement.
 * @param draft Positive inward wall angle in radians, negative for outward draft.
 * @param foot Straight wall height before the slope starts, less than absolute height.
 * @return Single closed solid or failure on collapse, crossing or an invalid dimension.
 */
[[nodiscard]] Body
TaperedExtrude(const Region& region, double height, double draft, double foot = 0.);

}

#endif
