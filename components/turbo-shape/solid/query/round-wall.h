/**
 * @file round-wall.h
 * @brief Resolves cylindrical supports for exact and display picks.
 * @details Adapted from SolidCraft kernel-solidcore topo. See solid/NOTICE.
 */

#ifndef TS_SOLID_QUERY_ROUND_WALL_H
#define TS_SOLID_QUERY_ROUND_WALL_H

#include "solid/topo/body.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Reads the cylinder frame and its material side before measuring trim extents.
 * @param shell Native shell.
 * @param face Wall index.
 * @param canonical Orient the axis consistently across placements.
 * @return Cylinder with its axial range still unset.
 */
[[nodiscard]] std::optional<CylinderFace>
RoundWall(const Boundary& shell, std::size_t face, bool canonical) noexcept;

}

#endif
