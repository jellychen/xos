/**
 * @file junction.h
 * @brief Connects branch ports without filling their openings.
 */

#ifndef TS_SKIN_JUNCTION_H
#define TS_SKIN_JUNCTION_H

#include "mesh.h"

namespace XOS::TS::Skin::Detail {

/**
 * @brief Builds a convex junction from four ordered vertices per branch.
 * @param rings Relative port corners, extended by a rear tip for one-sided junctions.
 * @param source Joint center and half widths for a one-sided fan.
 * @param first Index of the first ring in the packed mesh.
 * @param mesh Destination face streams.
 * @return False if the hull misses the joint center or cannot expose every opening.
 */
[[nodiscard]] bool
Join(std::pmr::vector<glm::dvec3>& rings, const Node& source, uint32_t first, Mesh& mesh);

}

#endif
