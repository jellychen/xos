/**
 * @file variable-cap.h
 * @brief Intersects a normalized variable band with an orthogonal end plane.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_CAP_H
#define TS_SOLID_BLEND_VARIABLE_CAP_H

#include "solid/query/intersection-trace.h"
#include "solid/surface/surface.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Marches an end section in the direction of the cap loop.
 * @param band Traced support with a planar transverse section.
 * @param arc Exact constant-U section with unit V range.
 * @param corner Spine endpoint before rounding.
 * @param upper Select the upper U bound and reverse the V march.
 * @return Complete crossing in space, band UV and cap coordinates along the contact axes.
 */
[[nodiscard]] std::optional<IntersectionTrace>
VariableCap(const Surface& band, const Curve& arc, glm::dvec3 corner, bool upper);

}

#endif
