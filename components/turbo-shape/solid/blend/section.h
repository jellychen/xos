/**
 * @file section.h
 * @brief Shares the normal section law between linear and circular edge construction.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_SECTION_H
#define TS_SOLID_BLEND_SECTION_H

#include "blend.h"
#include "solid/topo/round-profile.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Solves the normal section triangle for two setbacks and an optional radius.
 * @param edit Requested section law.
 * @param cosine Dot product of the two unit inward side directions.
 * @param first Whether the first side has priority before flipping.
 * @return Side distances and radius, or all zeros for invalid dimensions.
 */
[[nodiscard]] glm::dvec3 Setbacks(const EdgeBlend& edit, double cosine, bool first);

/**
 * @brief Rebuilds the incident planes and adds edge strips and corner patches.
 * @param body Source snapshot.
 * @param edits Dimensions keyed to original edges.
 * @return A verified closed candidate or an invalid handle.
 */
[[nodiscard]] Body BlendStraight(const Body& body, std::span<const EdgeBlend> edits);

/**
 * @brief Turns the modified meridian of a cylinder, cone or tube.
 * @param body Source snapshot.
 * @param profile Borrowed axial laws.
 * @param edits Dimensions on the circular rims.
 * @return A verified closed candidate or an invalid handle.
 */
[[nodiscard]] Body
BlendRims(const Body& body, const RoundProfile& profile, std::span<const EdgeBlend> edits);

}

#endif
