/**
 * @file shells.h
 * @brief Validates disconnected triangle shells and measures their containment depth.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_SHELLS_H
#define TS_SOLID_MESH_SHELLS_H

#include "facets.h"

namespace XOS::TS::Solid::Detail::Fit {

/**
 * @brief Dense shell inputs, indexed by the encounter order of each first triangle.
 */
struct Shells {
    /**
     * @brief Outward components, nesting depths, source triangle ownership and scale.
     */
    std::vector<MeshRepair>  parts_;
    std::vector<std::size_t> depth_;
    std::vector<Index>       group_;
    double                   size_ = 0.;
};

/**
 * @brief Rejects pinches, contacts, open fans and ambiguous nesting.
 * @param mesh Oriented material shells including any unused vertices.
 * @param group Component index for each source triangle.
 * @param budget Shared cancellation and winding allowance.
 * @return Independently indexed shells, or no value if unsafe.
 */
[[nodiscard]] std::optional<Shells>
Separate(const MeshRepair& mesh, std::vector<Index> group, Budget& budget);

}

#endif
