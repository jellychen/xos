/**
 * @file fan.h
 * @brief Ordered triangle neighbors for repeated fixed-topology brush samples.
 */
#ifndef TS_SCULPTER_GEO_FAN_H
#define TS_SCULPTER_GEO_FAN_H

#include "mesh.h"

#include <array>
#include <cstdint>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Consecutive neighbors bound one face of a closed triangular fan.
 * @details A zero count always selects the complete halfedge walk. Never
 * truncate a boundary, a high-valence vertex or a non-triangular polygon.
 */
struct DrawFan {
    std::array<Surface::Vertex, 7> neighbors_;
    std::uint16_t                  starts_ = 0;
    std::uint16_t                  count_  = 0;

    /**
     * @brief Cache one corner while visiting an outgoing edge in counterclockwise order.
     * @param rings Frozen surface supplying connectivity and canonical face starts.
     * @param edge Interior outgoing edge of the vertex being sampled.
     * @param next Neighbor at the end of this edge.
     * @return False if the entire ring must use the general validator.
     */
    [[nodiscard]] bool Append(const Rings& rings, Rings::Corner edge, Surface::Vertex next) {
        if (count_ == neighbors_.size()) {
            return false;
        }
        const auto side = rings.Next(edge);
        if (rings.Next(side) != rings.Prev(edge)) {
            return false;
        }
        const auto head  = Rings::Corner{edge.first, rings.faces_[edge.first.Index()]};
        const auto start = head == edge ? 1u : head == side ? 2u : 0u;
        starts_ |= start << (2 * count_);
        neighbors_[count_++] = next;
        return true;
    }
};

}
#endif
