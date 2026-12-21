/**
 * @file incidence.cc
 * @brief Pairs oriented edge uses by explicit identity or shared endpoints.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "incidence.h"

#include <limits>

namespace XOS::TS::Solid {

namespace Detail {
using Index          = std::uint32_t;
constexpr auto kNone = std::numeric_limits<Index>::max();

/**
 * @brief Adds a face trim and pairs each undirected segment exactly once.
 * @param shell Shell under construction.
 * @param ring Oriented positions in cyclic order.
 * @param uv Native trim coordinates in matching order.
 * @param edges Shared endpoint lookup.
 * @param ids Optional identities, one per outgoing edge in the ring.
 * @return False for an overused or inconsistently oriented edge.
 */
bool AddLoop(
    Boundary&                   shell,
    std::span<const Index>      ring,
    std::span<const glm::dvec2> uv,
    ShellEdges&                 edges,
    std::span<const Index>      ids) {
    if ((!uv.empty() && uv.size() != ring.size()) || (!ids.empty() && ids.size() != ring.size())) {
        return false;
    }
    const auto loop = Index(shell.loops_.size()), first = Index(shell.uses_.size());
    shell.loops_.push_back({Index(shell.faces_.size() - 1), first, Index(ring.size())});
    for (Index i = 0; i < ring.size(); ++i) {
        const auto j = i + 1 == ring.size() ? 0 : i + 1;
        const auto a = ring[i], b = ring[j], use = first + i;
        const auto key            = EdgeKey(a, b, ids.empty() ? 0 : ids[i]);
        const auto [it, inserted] = edges.try_emplace(key, Index(shell.edges_.size()));
        Index twin                = kNone;
        if (inserted) {
            shell.edges_.emplace_back(use, kNone);
        } else {
            auto& edge = shell.edges_[it->second];
            twin       = edge.x;
            if (edge.y != kNone || twin >= first || shell.uses_[twin].vertex_ != b ||
                shell.uses_[shell.uses_[twin].next_].vertex_ != a) {
                return false;
            }
            edge.y                  = use;
            shell.uses_[twin].twin_ = use;
        }
        shell.uses_.push_back(
            {a, it->second, loop, first + j, twin, uv.empty() ? glm::dvec2{} : uv[i]});
    }
    return true;
}
}

}
