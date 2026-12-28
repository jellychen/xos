/**
 * @file reach.h
 * @brief Verify local connectivity using complete descending paths to each tip.
 */

#ifndef TS_SCULPTER_STROKE_REACH_H
#define TS_SCULPTER_STROKE_REACH_H

#include "footprint.h"

#include <array>
#include <atomic>
#include <limits>

namespace XOS::TS::Sculpter::Detail {

/**
 * @brief Cache complete triangular stars alongside the frozen brush normals.
 * @param start Frozen surface matching the spatial index.
 * @param vertex Center vertex of the fan.
 * @param point Center position in model units.
 * @param fan Receives all neighbors in ring order, or a zero count for a general fan.
 * @return Unit normal, or zero if no direction can be measured.
 */
[[nodiscard]] inline glm::dvec3
DrawNormal(const SculptMesh& start, Surface::Vertex vertex, const glm::dvec3& point, DrawFan& fan) {
    /*
     * Draw only consumes the normal. Keep the general kernel's fan order
     * without gathering the Laplacian or boundary relaxation weights.
     */
    glm::dvec3 sum(0.);
    if (const auto* stencil = start.rings_->FindStencil(vertex)) {
        /*
         * Preserve the original addition order, including the closing wedge.
         * Only the IDs translate. Coordinates still come from this snapshot.
         */
        const auto offset = vertex.Index() % Stencil::kRun;
        fan.count_        = Stencil::kSides;
        fan.starts_       = stencil->starts_;
        for (std::size_t i = 0; i < Stencil::kSides; ++i) {
            fan.neighbors_[i] = Surface::Vertex(stencil->neighbors_[i].Index() + offset);
        }
        const auto first = Position(start, fan.neighbors_[0]) - point;
        auto       edge  = first;
        for (std::size_t i = 1; i < Stencil::kSides; ++i) {
            const auto next = Position(start, fan.neighbors_[i]) - point;
            sum += glm::cross(edge, next);
            edge = next;
        }
        sum += glm::cross(edge, first);
        return BrushUnit(sum);
    }

    fan.count_ = fan.starts_ = 0;
    bool complete            = true;
    for (auto edge : start.rings_->Fan(vertex)) {
        if (!edge.first.IsValid()) {
            complete = false;
            continue;
        }
        const auto a = start.rings_->ToVertex(edge);
        const auto b = start.rings_->ToVertex(start.rings_->Prev(start.rings_->Prev(edge)));
        sum += glm::cross(Position(start, a) - point, Position(start, b) - point);
        complete = complete && fan.Append(*start.rings_, edge, a);
    }
    if (!complete) {
        fan.count_ = 0;
    }
    return BrushUnit(sum);
}

/**
 * @brief Certify dense spherical patches without building a local edge graph.
 * @param mesh Surface indexed by the current gather.
 * @param tree Spatial index of the same surface used to choose reflected seeds.
 * @param patch All vertices strictly inside each sphere, including overlaps.
 * @param radius Gather radius.
 * @param count Upper bound on the number of candidates considered by the visitor.
 * @param visit Synchronous traversal testing the supplied predicate on each candidate.
 * @return True only when every candidate has a path to its own seed in each sphere.
 */
[[nodiscard]] bool CheckPaths(
    const SculptMesh& mesh,
    const VertexTree& tree,
    const Footprint&  patch,
    double            radius,
    size_t            count,
    const auto&       visit) {
    const auto face = patch.sample_.face_;
    if (!face.IsValid() || face.Index() >= mesh.FacesSize() || mesh.IsDeleted(face)) {
        return false;
    }
    /*
     * The primary brush starts at the hit polygon. Every reflection starts at
     * its own nearest gathered vertex, even where two brush tips overlap.
     * A missing reflected seed cannot be used to certify a different sphere.
     */
    const auto seeds = mesh.rings_->Vertices(face);
    if (seeds.size() < 3 || seeds.size() > 4 || (patch.count_ > 1 && !tree.Order())) {
        return false;
    }
    std::array<Surface::Vertex, 8> reflected{};
    for (size_t copy = 1; copy < patch.count_; ++copy) {
        reflected[copy] = tree.Nearest(mesh, patch.centers_[copy], radius);
    }

    /*
     * A strictly closer vertex is also in the gather. This increasing bound stays
     * below 1.45 radii. Each descending step must pay for its edge and the bound
     * of the next vertex so the complete path fits inside the surface budget.
     */
    const auto bound = [radius](double distance) { return 1.443 * distance + .006 * radius; };

    /*
     * Share a linear continuation budget across blocks. Reserve edge visits in
     * batches so a difficult vertex does not require a lock per neighbor.
     */
    constexpr size_t   kChunk = 256;
    const size_t       budget = 4 * count;
    std::atomic_size_t reserved{0};

    const auto reaches = [&](size_t            copy,
                             Surface::Vertex   v,
                             const glm::dvec3& p,
                             size_t&           remaining,
                             const DrawFan*    fan,
                             std::uint8_t&     firstNeighbor) {
        const auto& center = patch.centers_[copy];
        const auto  seed   = [&](Surface::Vertex vertex) {
            if (copy != 0) {
                return vertex == reflected[copy];
            }
            return vertex == seeds[0] || vertex == seeds[1] || vertex == seeds[2] ||
                   (seeds.size() == 4 && vertex == seeds[3]);
        };
        if (seed(v)) {
            return true;
        }
        const auto d         = glm::length(p - center);
        const auto allowance = bound(d);
        const auto closer    = [&](Surface::Vertex n) {
            const auto q = Position(mesh, n);
            const auto r = glm::length(q - center);
            return (r < d && allowance - bound(r) >= glm::length(q - p)) ||
                   (seed(n) && allowance - r >= glm::length(q - p));
        };

        /*
         * Adjacent stamps often descend through the same edge. Retest it against
         * the current center and seeds. Keep the fan order intact for winding
         * checks and try every other edge before paying for a longer path.
         */
        if (fan) {
            const unsigned hint = firstNeighbor - 1u;
            if (hint < fan->count_ && closer(fan->neighbors_[hint])) {
                return true;
            }
            for (unsigned i = 0; i < fan->count_; ++i) {
                if (i != hint && closer(fan->neighbors_[i])) {
                    firstNeighbor = static_cast<std::uint8_t>(i + 1);
                    return true;
                }
            }
        } else {
            for (auto n : mesh.Vertices(v)) {
                if (closer(n)) {
                    return true;
                }
            }
        }

        /*
         * At grazing angles, follow actual edges until the remaining allowance
         * covers a closer vertex or seed. Failure still invokes the exact walk.
         */
        auto   cursor   = v;
        double distance = d;
        double left     = allowance;
        for (size_t step = 0; step < 384; ++step) {
            const auto from         = Position(mesh, cursor);
            auto       best         = cursor;
            double     score        = std::numeric_limits<double>::infinity();
            double     cost         = 0.;
            double     nextDistance = distance;
            for (auto next : mesh.Vertices(cursor)) {
                if (!remaining) {
                    if (reserved.fetch_add(kChunk, std::memory_order_relaxed) >= budget) {
                        return false;
                    }
                    remaining = kChunk;
                }
                --remaining;
                const auto q      = Position(mesh, next);
                const auto r      = glm::length(q - center);
                const bool atSeed = seed(next);
                if (!atSeed && r >= distance) {
                    continue;
                }
                const double length = glm::length(q - from);
                const double suffix = atSeed ? r : bound(r);
                if (left - length >= suffix) {
                    return true;
                }
                if (!atSeed && length + suffix < score) {
                    score        = length + suffix;
                    best         = next;
                    cost         = length;
                    nextDistance = r;
                }
            }
            if (cursor == best || left < cost) {
                return false;
            }
            left -= cost;
            cursor   = best;
            distance = nextDistance;
        }
        return false;
    };
    return visit(reaches);
}

/**
 * @brief Assign every spatial slot its union of independently reachable brush tips.
 * @param start Geometry frozen at stroke start.
 * @param tree Index for the same positions and immutable vertex order.
 * @param patch Bound spatial blocks, one writer per slot.
 * @param stop Do not publish partially evaluated masks after cancellation.
 * @return False on cancellation or if the hit needs the general candidate path.
 */
[[nodiscard]] bool GatherReflections(
    const SculptMesh&      start,
    const VertexTree&      tree,
    Footprint&             patch,
    const std::stop_token& stop = {});
}

#endif
