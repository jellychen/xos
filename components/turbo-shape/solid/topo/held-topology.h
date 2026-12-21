/**
 * @file held-topology.h
 * @brief Exchanges boundary incidence in the owning kernel's identifiers.
 * @details C++20 adaptation of SolidCraft kernel-api topology. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_HELD_TOPOLOGY_H
#define TS_SOLID_TOPO_HELD_TOPOLOGY_H

#include "topology-region.h"
#include "topology-shell.h"

#include <array>
#include <cstdint>
#include <optional>

namespace XOS::TS::Solid {

class Body;

/**
 * @brief Topology without geometry. Face and edge tables may arrive in any order.
 * @details A single record can describe solids, cavities, sheets, wires and isolated vertices.
 */
struct HeldTopology {
    /**
     * @brief Opaque identifiers including zero and the largest unsigned 64-bit value.
     */
    using Id     = std::uint64_t;
    using Loop   = TopologyLoop<Id>;
    using Shell  = TopologyShell<Id>;
    using Region = TopologyRegion<Shell>;

    /**
     * @brief Exterior first, with shared shells repeated for each owning region.
     */
    std::vector<Region> regions_;

    /**
     * @brief Face identifiers and loops in natural surface orientation.
     */
    std::vector<std::pair<Id, std::vector<Loop>>> faces_;

    /**
     * @brief Edge identifiers with start and end vertex identifiers.
     */
    std::vector<std::pair<Id, std::array<Id, 2>>> edges_;

    /**
     * @brief Takes a topology-only snapshot of one immutable body.
     * @param body Validated solid with a closed outer shell.
     * @return Native face, edge and vertex references or no value for an empty handle.
     */
    [[nodiscard]] static std::optional<HeldTopology> FromBody(const Body& body);

private:

    friend class BodyCompound;

    /**
     * @brief Adds one validated shell to a preallocated region and the shared exterior.
     * @param body Valid single-shell snapshot.
     * @param source Stable input ordinal occupying the high identifier bits.
     * @param region Preallocated bounded region index.
     */
    void Append(const Body& body, std::uint32_t source, std::size_t region);
};

}

#endif
