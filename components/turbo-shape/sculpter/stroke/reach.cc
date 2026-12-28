/**
 * @file reach.cc
 * @brief Prove or compute bounded surface paths for independent brush reflections.
 */

#include "reach.h"

#include "batch.h"
#include "frontier.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <limits>

namespace XOS::TS::Sculpter::Detail {

namespace {

/**
 * @brief Maximum edge-path length in brush radii, including the distance to the seed.
 */
constexpr double kPathStretch = 1.45;

/**
 * @brief Test sparse candidates without retaining mutable hints in the previous stamp.
 * @param mesh Frozen surface used to measure edge lengths.
 * @param tree Bounds for the gathered surface.
 * @param patch Gathered vertices and read-only neighbor cache.
 * @param radius Brush radius in model units.
 * @param stop Skip remaining vertex ranges on cancellation.
 * @return True if every candidate is certified to reach the hit.
 */
bool DescendsToHit(
    const SculptMesh&      mesh,
    const VertexTree&      tree,
    const Footprint&       patch,
    double                 radius,
    const std::stop_token& stop) {
    return CheckPaths(
        mesh, tree, patch, radius, patch.candidates_.size(), [&](const auto& reaches) {
            constexpr size_t     grain    = 512;
            const auto&          vertices = patch.candidates_;
            std::vector<uint8_t> proven((vertices.size() + grain - 1) / grain);
            SculptFor(proven.size(), 1, [&](size_t block) {
                if (stop.stop_requested()) {
                    return;
                }
                size_t       remaining = 0;
                const size_t end       = std::min(vertices.size(), (block + 1) * grain);
                for (size_t i = block * grain; i < end; ++i) {
                    const auto [vertex, copies] = vertices[i];
                    const auto   point          = Position(mesh, vertex);
                    std::uint8_t first          = 1;
                    for (unsigned bits = copies; bits; bits &= bits - 1) {
                        if (!reaches(
                                std::countr_zero(bits),
                                vertex,
                                point,
                                remaining,
                                patch.CachedFan(vertex),
                                first)) {
                            return;
                        }
                    }
                }
                proven[block] = 1;
            });
            return std::find(proven.begin(), proven.end(), 0) == proven.end();
        });
}

/**
 * @brief Share the exact hit seeds between the local and full geodesic walks.
 * @param mesh Immutable surface used for distances.
 * @param patch Reflected brush centers and gathered candidates.
 * @param copy Index of the current symmetry copy.
 * @param offer Receive a candidate seed and its distance from the hit.
 */
template <class Offer>
void SeedPaths(const SculptMesh& mesh, const Footprint& patch, size_t copy, const Offer& offer) {
    if (!copy && patch.sample_.face_.IsValid() && patch.sample_.face_.Index() < mesh.FacesSize() &&
        !mesh.IsDeleted(patch.sample_.face_)) {
        for (auto v : mesh.Vertices(patch.sample_.face_)) {
            offer(v, glm::length(Position(mesh, v) - patch.centers_[copy]));
        }
    } else {
        double          closest = std::numeric_limits<double>::infinity();
        Surface::Vertex seed;
        for (const auto& [v, bits] : patch.candidates_) {
            if (!(bits & (1u << copy))) {
                continue;
            }
            const auto   delta = Position(mesh, v) - patch.centers_[copy];
            const double d     = glm::dot(delta, delta);
            if (d < closest) {
                closest = d;
                seed    = v;
            }
        }
        if (seed.IsValid()) {
            offer(seed, std::sqrt(closest));
        }
    }
}

/**
 * @brief Find reachable candidates using exact edge lengths, including detours
 * outside a sphere. Scheduling bands do not change the accepted path budget.
 * @param mesh Frozen positions and ordered neighbors.
 * @param distances Exclusive distance pages, initially infinite for every vertex.
 * @param pending Empty frontier shared across successive mirror queries.
 * @param radius Positive model-space radius used to derive the path budget.
 * @param center Optional sphere center. Omit when the caller needs all distances.
 * @param seed Offers one reflected vertex or the corners of the picked face.
 * @param reached Records each vertex on first discovery, before its cost is final.
 * @param stop Stop expanding paths at the next queue page boundary.
 * @throws std::bad_alloc If the queue or a distance page cannot grow.
 */
void Flood(
    const SculptMesh&      mesh,
    Scratch<double>&       distances,
    Frontier&              pending,
    double                 radius,
    const glm::dvec3*      center,
    const auto&            seed,
    const auto&            reached,
    const std::stop_token& stop) {
    /*
     * A shortest path needs at most one visit per vertex. Pad the return
     * bound for accumulated floating-point error on that many edges. Only
     * the pruning test gets slack, never the accepted distance.
     */
    constexpr auto infinity = std::numeric_limits<double>::infinity();
    const double   budget   = kPathStretch * radius;
    const double slack  = 16. * std::numeric_limits<double>::epsilon() * (1. + mesh.VerticesSize());
    const double padded = radius * (1. + slack);

    /*
     * Costs stay in the distance pages. Register a vertex only once, even
     * if a shorter path reschedules it before the current band is drained.
     */
    const auto relax = [&](Surface::Vertex v, double cost, double best) {
        if (cost < best && cost <= budget) {
            if (best == infinity) {
                reached(v.Index());
            }
            pending.Push(v, cost, best);
            distances.Touch(v.Index()) = cost;
        }
    };
    seed([&](Surface::Vertex v, double cost) { relax(v, cost, distances.Get(v.Index())); });
    pending.Drain(
        [&](Surface::Vertex v) {
            const auto cost = distances.Prepared(v.Index());
            if (!pending.Current(cost)) {
                return;
            }
            const auto p = Position(mesh, v);

            /*
             * A path leaving the sphere must still pay at least the straight-line
             * distance back to its boundary. Leave slack for roundoff. This check
             * filters expansion only, never a candidate inside the sphere.
             */
            if (center && cost > padded) {
                const auto delta = p - *center;
                const auto reach = padded + (budget - cost);
                if (glm::dot(delta, delta) > reach * reach) {
                    return;
                }
            }

            /*
             * Read the six independent distances before any queue or page writes.
             * Only a verified regular fan can use this schedule. Each edge still
             * uses the frozen positions, original ring order and exact path cost.
             */
            if (const auto* stencil = mesh.rings_->FindStencil(v)) {
                const auto                                   offset = v.Index() % Stencil::kRun;
                std::array<Surface::Vertex, Stencil::kSides> neighbors;
                std::array<double, Stencil::kSides>          costs;
                for (size_t i = 0; i < Stencil::kSides; ++i) {
                    const auto id = stencil->neighbors_[i].Index() + offset;
                    neighbors[i]  = Surface::Vertex(id);
                    costs[i]      = distances.Get(id);
                }
                for (size_t i = 0; i < Stencil::kSides; ++i) {
                    if (costs[i] > cost) {
                        const auto n = neighbors[i];
                        relax(n, cost + glm::length(Position(mesh, n) - p), costs[i]);
                    }
                }
            } else {
                for (auto n : mesh.Vertices(v)) {
                    const auto best = distances.Get(n.Index());
                    if (best > cost) {
                        relax(n, cost + glm::length(Position(mesh, n) - p), best);
                    }
                }
            }
        },
        stop);
}

/**
 * @brief Resolve unproven tips independently, then remove unreachable mask bits.
 * @param start Read-only surface frozen for this stroke.
 * @param tree Frozen index supplying the nearest seed for each reflection.
 * @param patch Bound blocks. Each task can only clear its own bit in the sphere mask.
 * @param incomplete Nonzero bit set of tips lacking a full path certificate.
 * @param stop Skip subsequent reflections and avoid publishing incomplete masks.
 * @throws std::bad_alloc If a frontier or its lazy distance pages cannot grow.
 */
void ResolveTips(
    const SculptMesh&      start,
    const VertexTree&      tree,
    Footprint&             patch,
    unsigned               incomplete,
    const std::stop_token& stop) {
    /*
     * Size concurrent distance tables as if all pages were populated. The
     * 160 MiB allowance covers four tables on a five-million-vertex mesh.
     * Always allow one sparse walk, even for models above this allowance.
     */
    constexpr size_t maxTips = 4;
    constexpr size_t entries = (160u * 1024 * 1024) / sizeof(double);
    const auto       lanes   = std::clamp(entries / start.VerticesSize(), size_t{1}, maxTips);
    const double     radius  = patch.brush_.radius_;
    const double     budget  = kPathStretch * radius;
    auto&            blocks  = patch.blocks_;
    while (incomplete && !stop.stop_requested()) {
        /*
         * Each tip owns its frontier and a sparse distance map. The full walk
         * can leave the sphere and re-enter it along a shorter surface path.
         */
        std::array<unsigned, maxTips> copies;
        size_t                        count = 0;
        while (incomplete && count < lanes) {
            copies[count++] = std::countr_zero(incomplete);
            incomplete &= incomplete - 1;
        }
        SculptFor(count, 1, [&](size_t lane) {
            const auto copy = copies[lane];
            const auto seed = [&](const auto& offer) {
                if (!copy) {
                    SeedPaths(start, patch, 0, offer);
                    return;
                }
                const auto& center = patch.centers_[copy];
                const auto  v      = tree.Nearest(start, center, radius);
                if (v.IsValid()) {
                    offer(v, glm::length(Position(start, v) - center));
                }
            };
            Scratch<double> distances(std::numeric_limits<double>::infinity());
            distances.Resize(start.VerticesSize());
            Frontier pending(budget, blocks.capacity_);
            Flood(
                start,
                distances,
                pending,
                radius,
                &patch.centers_[copy],
                seed,
                [](unsigned) {},
                stop);
            if (stop.stop_requested()) {
                return;
            }

            /*
             * Consume the sparse table on its allocating worker. Concurrent
             * tips can only clear disjoint bits. The synchronous join publishes
             * the final masks before any non-atomic access by the brush.
             */
            const auto bit = static_cast<std::uint8_t>(1u << copy);
            for (size_t index = 0; index < blocks.active_.size(); ++index) {
                if (!(blocks.ranges_[index].candidates_ & bit)) {
                    continue;
                }
                auto& block = *blocks.active_[index];
                for (size_t i = block.first_; i < block.end_; ++i) {
                    std::atomic_ref mask(block.copies_[i % DrawBlock::kSize]);
                    if ((mask.load(std::memory_order_relaxed) & bit) &&
                        distances.Get((*blocks.order_)[i].Index()) > budget) {
                        mask.fetch_and(static_cast<std::uint8_t>(~bit), std::memory_order_relaxed);
                    }
                }
            }
        });
    }
}
}

/**
 * @brief Assign every spatial slot its union of independently reachable brush tips.
 * @param start Geometry frozen at stroke start.
 * @param tree Index for the same positions and immutable vertex order.
 * @param patch Bound spatial blocks, one writer per slot.
 * @param stop Skip remaining blocks and searches after a cancellation request.
 * @return False on cancellation or if this hit needs the general candidate path.
 * @throws std::bad_alloc If scratch pages or queues cannot grow.
 */
bool GatherReflections(
    const SculptMesh&      start,
    const VertexTree&      tree,
    Footprint&             patch,
    const std::stop_token& stop) {
    /*
     * Every sphere has its own path certificate. If a vertex cannot prove its
     * path, finish collecting the masks but only flood the inconclusive spheres.
     */
    auto&                 blocks = patch.blocks_;
    const double          radius = patch.brush_.radius_;
    std::atomic<unsigned> failed{0};
    const auto            gather = [&](const auto& reaches) {
        SculptFor(blocks.active_.size(), 1, [&](size_t index) {
            /*
             * Once a tip needs the exact walk, later blocks can skip just its
             * certificate. A stale read only costs another proof attempt.
             */
            if (stop.stop_requested()) {
                return;
            }
            auto&      block      = *blocks.active_[index];
            const auto range      = blocks.ranges_[index];
            unsigned   unresolved = failed.load(std::memory_order_relaxed);
            size_t     remaining  = 0;
            for (size_t i = block.first_; i < block.end_; ++i) {
                const auto local  = i % DrawBlock::kSize;
                const auto v      = (*blocks.order_)[i];
                const auto p      = Position(start, v);
                auto&      copies = block.copies_[local];
                copies            = range.inside_;
                for (unsigned bits = range.candidates_ & ~range.inside_; bits; bits &= bits - 1) {
                    const auto j     = std::countr_zero(bits);
                    const auto delta = p - patch.centers_[j];
                    if (glm::dot(delta, delta) < radius * radius) {
                        copies |= 1u << j;
                    }
                }
                if (!copies) {
                    continue;
                }

                /*
                 * All tips use the same frozen normal and fan, even when one
                 * of them requires an exact walk through other blocks.
                 */
                auto& fan   = block.fans_[local];
                auto& first = block.first_neighbor_[local];
                if (!first) {
                    block.directions_[local] = DrawNormal(start, v, p, fan);
                    first                    = 1;
                }
                for (unsigned bits = copies & ~unresolved; bits; bits &= bits - 1) {
                    const auto j = std::countr_zero(bits);
                    if (!reaches(j, v, p, remaining, fan.count_ ? &fan : nullptr, first)) {
                        const auto bit = 1u << j;
                        unresolved = failed.fetch_or(bit, std::memory_order_relaxed) | bit;
                    }
                }
            }
        });
        return !stop.stop_requested();
    };
    if (!patch.brush_.connected_only_) {
        return gather([](const auto&...) { return true; });
    }
    if (!CheckPaths(start, tree, patch, radius, blocks.capacity_, gather)) {
        return false;
    }
    const auto incomplete = failed.load(std::memory_order_relaxed);
    if (incomplete) {
        ResolveTips(start, tree, patch, incomplete, stop);
    }
    return !stop.stop_requested();
}

/**
 * @brief Visit the gathered patch once in hop order, improving pending paths in place.
 * @param mesh Surface used by the current gather.
 * @param budget Maximum permitted distance along real edges from the hit.
 * @param stop Check cancellation between mirrors and within a long traversal.
 * @return True only if a bounded path was found to every candidate.
 */
bool Footprint::ProvePaths(const SculptMesh& mesh, double budget, const std::stop_token& stop) {
    const double infinity = std::numeric_limits<double>::infinity();
    const size_t count    = candidates_.size();
    // Bound temporary storage for oversized projected tips. Use the ordinary
    // search if the compact graph would consume more than about 40 MiB.
    if (count > 512 * 1024) {
        return false;
    }
    touched_.reserve(count);
    fans_.resize(count);
    costs_.assign(count, infinity);
    for (size_t i = 0; i < count; ++i) {
        distances_.Touch(candidates_[i].first.Index()) = static_cast<double>(i);
    }
    /*
     * Read the scattered halfedge fans in parallel. The wavefront below only
     * visits dense local indices. Round lengths up so the compact graph can
     * never accept a path longer than the double precision budget.
     */
    SculptFor(count, 512, [&](size_t i) {
        auto&      fan = fans_[i];
        const auto v   = candidates_[i].first;
        const auto p   = Position(mesh, v);
        fan.count_     = 0;
        for (auto n : mesh.Vertices(v)) {
            const auto slot = distances_.Get(n.Index());
            if (slot == infinity) {
                continue;
            }
            const double length        = glm::length(Position(mesh, n) - p);
            const float  packed        = length <= std::numeric_limits<float>::max()
                                             ? static_cast<float>(length)
                                             : std::numeric_limits<float>::infinity();
            fan.neighbors_[fan.count_] = static_cast<unsigned>(slot);
            fan.lengths_[fan.count_] = packed < length ? std::nextafter(packed, INFINITY) : packed;
            if (++fan.count_ == fan.neighbors_.size()) {
                break;
            }
        }
    });
    // Mirror copies share edge lengths but can never borrow another copy's seeds.
    bool complete = !stop.stop_requested();
    for (size_t copy = 0; copy < count_ && complete; ++copy) {
        if (copy) {
            std::fill(costs_.begin(), costs_.end(), infinity);
        }
        touched_.clear();
        const auto offer = [&](unsigned i, double cost) {
            if (cost <= budget && cost < costs_[i]) {
                if (costs_[i] == infinity) {
                    touched_.push_back(i);
                }
                costs_[i] = cost;
            }
        };
        SeedPaths(mesh, *this, copy, [&](Surface::Vertex v, double cost) {
            const auto slot = distances_.Get(v.Index());
            if (slot != infinity) {
                offer(static_cast<unsigned>(slot), cost);
            }
        });
        for (size_t i = 0; i < touched_.size() && touched_.size() < count; ++i) {
            /*
             * Always reach the distance reset below. The table currently
             * contains temporary indices, not costs for a subsequent flood.
             */
            if (i % DrawBlock::kSize == 0 && stop.stop_requested()) {
                complete = false;
                break;
            }
            const auto& fan  = fans_[touched_[i]];
            const auto  cost = costs_[touched_[i]];
            for (unsigned j = 0; j < fan.count_; ++j) {
                offer(fan.neighbors_[j], cost + fan.lengths_[j]);
            }
        }
        if (complete && touched_.size() < count) {
            for (size_t i = 0; i < count; ++i) {
                if ((candidates_[i].second & (1u << copy)) && costs_[i] == infinity) {
                    complete = false;
                    break;
                }
            }
        }
    }
    // This is an inclusion proof only. Folds, thin sheets and detours still
    // use the exact bounded shortest-path search after restoring the scratch.
    touched_.clear();
    for (const auto& item : candidates_) {
        distances_.Prepared(item.first.Index()) = infinity;
    }
    return complete;
}

/**
 * @brief Bound a shortest-path flood by the brush footprint, independently per mirror.
 * @param mesh Current stroke surface.
 * @param tree Spatial index with the same positions as the surface.
 * @param radius Gather radius including the midpoint margin when refining.
 * @param stop Reset touched distances before leaving an interrupted wave.
 * @throws std::bad_alloc If scratch pages or queues cannot grow.
 */
void Footprint::LimitToSurface(
    const SculptMesh&      mesh,
    const VertexTree&      tree,
    double                 radius,
    const std::stop_token& stop) {
    /*
     * A very small pressure-scaled radius can underflow to zero. The strict
     * gather is empty in that case and no surface distances are needed.
     */
    if (stop.stop_requested() || candidates_.empty()) {
        return;
    }
    if (candidates_.size() >= 512 && brush_.tool_ != Tool::GRAB_2D &&
        brush_.tool_ != Tool::DENSITY && DescendsToHit(mesh, tree, *this, radius, stop)) {
        return;
    }
    if (stop.stop_requested()) {
        return;
    }
    const auto size = mesh.VerticesSize();
    distances_.Resize(size);
    reachable_.Resize(size);
    if (candidates_.size() >= 512 && brush_.tool_ != Tool::DENSITY &&
        ProvePaths(mesh, kPathStretch * radius, stop)) {
        return;
    }
    if (stop.stop_requested()) {
        return;
    }
    for (const auto& [v, bits] : candidates_) {
        reachable_.Touch(v.Index()) = 0;
    }

    /*
     * Allow the longer edge route around a quad diagonal. Every copy owns one
     * bit of the final mask, even when the tips straddle the symmetry plane.
     */
    const double budget = kPathStretch * radius;
    Frontier     pending(budget, candidates_.size());
    for (size_t j = 0; j < count_; ++j) {
        Flood(
            mesh,
            distances_,
            pending,
            radius,
            nullptr,
            [&](const auto& offer) { SeedPaths(mesh, *this, j, offer); },
            [&](unsigned id) { touched_.push_back(id); },
            stop);

        if (stop.stop_requested()) {
            /*
             * None of these labels will be published. Release whole pages
             * instead of writing back an abandoned per-vertex mask.
             */
            distances_.Release();
            touched_.clear();
            return;
        }

        /*
         * This serial path shares its distance pages across tips. Reset only
         * the visited entries before offering the next independent seed.
         */
        for (auto id : touched_) {
            distances_.Prepared(id) = std::numeric_limits<double>::infinity();
            reachable_.Touch(id) |= 1u << j;
        }
        touched_.clear();
    }
    for (auto& [v, bits] : candidates_) {
        bits &= reachable_.Get(v.Index());
    }
    std::erase_if(candidates_, [](const auto& item) { return !item.second; });
}
}
