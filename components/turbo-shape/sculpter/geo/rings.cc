/**
 * @file rings.cc
 * @brief Certify repeated neighborhoods once per immutable sculpt topology.
 */

#include "rings.h"

#include "fan.h"
#include "sculpter/stroke/batch.h"

#include <algorithm>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Verify every outgoing edge and triangle start in one complete run.
 * @param rings Final ordered connectivity, including rim markers.
 * @param first First vertex slot of a full run.
 * @return A translated fan or an invalid entry on the first mismatch.
 */
Stencil MatchRun(const Rings& rings, std::size_t first) {
    Stencil result;
    for (std::size_t offset = 0; offset < Stencil::kRun; ++offset) {
        /*
         * A different valence, an open fan or even a cyclic shift invalidates
         * the run. The general walk remains the source of truth.
         */
        const auto fan = rings.Fan(Surface::Vertex(first + offset));
        if (fan.size() != Stencil::kSides) {
            return {};
        }
        DrawFan ordered;
        for (std::size_t i = 0; i < fan.size(); ++i) {
            const auto edge = fan[i];
            const auto next = rings.ToVertex(edge);
            if (!edge.first.IsValid() || !ordered.Append(rings, edge, next)) {
                return {};
            }
            /*
             * Check the closing edge explicitly. A reordered or reversed fan
             * must never change the cross products used for a brush normal.
             */
            if (rings.ToVertex(rings.Next(edge)) != rings.ToVertex(fan[(i + 1) % fan.size()])) {
                return {};
            }
            if (!offset) {
                result.neighbors_[i] = next;
            } else if (
                next.Index() < offset || next.Index() - offset != result.neighbors_[i].Index()) {
                return {};
            }
        }
        if (!offset) {
            result.starts_ = ordered.starts_;
        } else if (result.starts_ != ordered.starts_) {
            return {};
        }
    }
    return result;
}

}

/**
 * @brief Share exact repeated fans across all snapshots of this topology.
 * @throws std::bad_alloc If the per-run table cannot be allocated.
 */
void Rings::BuildStencils() {
    /*
     * Partial runs always use the ordinary fan. Each task owns one complete
     * entry, with no writes to the ordered incidence data it verifies.
     */
    std::vector<Stencil> table(deleted_.size() / Stencil::kRun);
    SculptFor(
        table.size(), 16, [&](std::size_t i) { table[i] = MatchRun(*this, i * Stencil::kRun); });

    /*
     * Irregular meshes retain no table. Disconnect the old storage even when
     * building on a reused destination that no longer has regular regions.
     */
    if (std::ranges::none_of(table, [](const Stencil& s) { return s.neighbors_[0].IsValid(); })) {
        std::vector<Stencil>().swap(stencils_);
    } else {
        stencils_.swap(table);
    }
}

}
