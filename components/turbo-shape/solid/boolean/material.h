/**
 * @file material.h
 * @brief Unites sketch material and checks exact solid reflections.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_BOOLEAN_MATERIAL_H
#define TS_SOLID_BOOLEAN_MATERIAL_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid {

/**
 * @brief Unites coplanar polygonal material before evaluating contacts between islands.
 * @param regions Nonempty set of sketches, each in its own coplanar frame.
 * @return Disjoint components in the first frame, or no value for an unsafe boundary.
 */
[[nodiscard]] std::optional<std::vector<Region>> RegionUnion(std::span<const Region> regions);

/**
 * @brief Extrudes the union of all coplanar sketches between two signed levels.
 * @param regions Nonempty polygonal regions with optional holes.
 * @param start Lower level along the first sketch normal.
 * @param end Upper level, strictly above start.
 * @return All connected solids in canonical order, or no value if any component fails.
 */
[[nodiscard]] std::optional<std::vector<Body>>
ExtrudeMaterial(std::span<const Region> regions, double start, double end);

/**
 * @brief Tests reflection symmetry of the combined material of several solids.
 * @param parts Nonempty immutable solids expressed in one world frame.
 * @param origin Point on the mirror plane.
 * @param normal Finite nonzero plane normal.
 * @return True for equal material, false for a proven difference, or no value if indeterminate.
 */
[[nodiscard]] std::optional<bool>
MirrorSymmetric(std::span<const Body> parts, glm::dvec3 origin, glm::dvec3 normal);

/**
 * @brief Tests reflection symmetry of one solid.
 * @param body Immutable source solid.
 * @param origin Point on the mirror plane.
 * @param normal Finite nonzero plane normal.
 * @return True for equal material, false for a proven difference, or no value if indeterminate.
 */
[[nodiscard]] std::optional<bool>
MirrorSymmetric(const Body& body, glm::dvec3 origin, glm::dvec3 normal);

}

#endif
