/**
 * @file rim.h
 * @brief Defines the indexed rim and its two reference triangulation strategies.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_RIM_H
#define TS_SOLID_MESH_RIM_H

#include "facets.h"

#include <unordered_map>

namespace XOS::TS::Solid::Detail::Fit {

/**
 * @brief Edge use counts before a boundary loop is capped.
 */
using Occupancy = std::unordered_map<Pair, Index>;

/**
 * @brief Selects an unoccupied cap with the least possible maximum bend.
 * @param mesh Source triangle positions.
 * @param loop Boundary vertices in the orientation needed to close the hole.
 * @param rim Incident unit normal on each loop side.
 * @param used Preexisting edge use counts.
 * @param budget Remaining trials for all boundaries together.
 * @return Ordered triangles, empty for an unfilled loop or no value on interruption.
 */
[[nodiscard]] std::optional<std::vector<Triangle>> Cap(
    const MeshRepair&      mesh,
    std::span<const Index> loop,
    std::span<const Point> rim,
    const Occupancy&       used,
    Budget&                budget);

}

#endif
