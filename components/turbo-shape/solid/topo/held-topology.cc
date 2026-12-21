/**
 * @file held-topology.cc
 * @brief Reconstructs natural face loops from the outward half-edge traversal.
 * @details C++20 adaptation of SolidCraft kernel-api topology. See solid/NOTICE.
 */

#include "held-topology.h"
#include "body.h"

namespace XOS::TS::Solid {

/**
 * @brief Keeps the boundary's native indices and the orientation of each spatial edge.
 * @param body Shared validated body.
 * @return Independent record or no value for a missing body.
 */
std::optional<HeldTopology> HeldTopology::FromBody(const Body& body) {
    if (!body) {
        return {};
    }
    HeldTopology held;
    held.regions_.resize(2);
    held.faces_.reserve(body.Shell().faces_.size());
    held.edges_.reserve(body.Shell().edges_.size());
    held.Append(body, 0, 1);
    return held;
}

/**
 * @brief Qualifies local indices by original input ordinal while preserving traversal sense.
 * @param body Valid closed snapshot.
 * @param source High identifier bits for this input.
 * @param region Destination bounded region in the prepared record.
 */
void HeldTopology::Append(const Body& body, std::uint32_t source, std::size_t region) {
    const auto&   shell = body.Shell();
    const Id      base  = Id(source) << 32;
    FaceShell<Id> outer;
    outer.faces_.reserve(shell.faces_.size());
    for (std::size_t f = 0; f < shell.faces_.size(); ++f) {
        const bool forward = !shell.geometry_ || !shell.geometry_->reversed_[f];
        outer.faces_.emplace_back(base | f, forward);
        auto& loops = faces_.emplace_back(base | f, std::vector<Loop>{}).second;
        loops.reserve(shell.faces_[f].size_);
        for (const auto& ring : body.FaceLoops(f)) {
            auto& edges = std::get<0>(loops.emplace_back(std::in_place_index<0>, ring.size_));
            for (std::size_t i = 0; i < ring.size_; ++i) {
                const auto use                          = ring.first_ + i;
                const auto edge                         = shell.uses_[use].edge_;
                const bool primary                      = shell.edges_[edge].x == use;
                edges[forward ? i : ring.size_ - 1 - i] = {base | edge, primary == forward};
            }
        }
    }
    for (std::size_t e = 0; e < shell.edges_.size(); ++e) {
        const auto endpoints = *body.EdgeVertices(e);
        edges_.emplace_back(base | e, std::array<Id, 2>{base | endpoints.x, base | endpoints.y});
    }
    regions_[0].shells_.emplace_back(outer);
    regions_[region].shells_.emplace_back(std::move(outer));
}

}
