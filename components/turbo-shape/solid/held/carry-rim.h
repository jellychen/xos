/**
 * @file carry-rim.h
 * @brief Clips the material of an overhanging pocket bevel at the outer surface.
 * @details Adapted from SolidCraft fill_past_rim. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_CARRY_RIM_H
#define TS_SOLID_HELD_CARRY_RIM_H

#include "solid/blend/blend.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Rebuilds the original planar incidence after shifting contact and rim vertices.
 * @param body Original planar shell.
 * @param points Replacement positions in source vertex order.
 * @return Checked candidate, absent when a trim or support no longer fits.
 */
[[nodiscard]] Body RebuildRim(const Body& body, std::span<const glm::dvec3> points);

/**
 * @brief Extends straight or circular pocket walls and clips their bevels at the planar rim.
 * @param body Immutable stock.
 * @param picks Edge selections on the same pocket floor.
 * @param law Setbacks or angle relative to the original first support.
 * @return Closed solid or an empty handle for an unsupported or collapsing pocket.
 */
[[nodiscard]] Body FillPastRim(const Body& body, std::span<const glm::dvec3> picks, EdgeBlend law);

}

#endif
