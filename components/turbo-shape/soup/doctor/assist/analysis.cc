/**
 * @file analysis.cc
 * @brief Builds a revision-local face, edge and boundary selection index.
 */

#include "analysis.h"
#include "soup/doctor/components.h"

#include <algorithm>
#include <array>
#include <numeric>

namespace XOS::TS::SoupDoctor {
namespace {

using Indices = std::vector<uint32_t>;
using Side    = std::array<uint32_t, 2>;

/**
 * @brief Removes duplicate selection entries and fixes their iteration order.
 * @param values Source indices or canonical sides.
 */
template <class T>
void NormalizeSelection(std::vector<T>& values) {
    std::ranges::sort(values);
    values.erase(std::unique(values.begin(), values.end()), values.end());
}

/**
 * @brief Extracts only closed, unbranched cycles. An ambiguous region stays selectable.
 * @param analysis Index receiving simple contours in deterministic order.
 * @param region One connected set of boundary edges.
 * @param neighbors Scratch neighbor pairs reused for each boundary.
 */
void Trace(Analysis& analysis, Region& region, std::vector<Edge>& neighbors) {
    if (region.vertices_.size() < 3 || region.edges_.size() != region.vertices_.size()) {
        return;
    }
    for (auto id : region.vertices_) {
        neighbors[id] = {UINT32_MAX, UINT32_MAX};
    }
    for (const auto& edge : region.edges_) {
        for (unsigned i = 0; i < 2; ++i) {
            auto& pair = neighbors[edge[i]];
            if (pair[1] != UINT32_MAX) {
                return;
            }
            pair[pair[0] != UINT32_MAX] = edge[1 - i];
        }
    }

    /*
     * A canonical start and direction are independent of input winding.
     * The actual oriented closure is derived again from the normalized mesh.
     */
    Indices loop;
    loop.reserve(region.vertices_.size());
    uint32_t previous = UINT32_MAX;
    auto     current  = region.vertices_.front();
    do {
        if (current == UINT32_MAX || loop.size() >= region.vertices_.size()) {
            return;
        }
        loop.push_back(current);
        const auto pair = neighbors[current];
        const auto next = pair[0] == previous ? pair[1] : pair[0];
        previous        = current;
        current         = next;
    } while (current != loop.front());
    if (loop.size() == region.vertices_.size()) {
        region.boundary_ = analysis.boundaries_.size();
        analysis.boundaries_.push_back(std::move(loop));
    }
}

}

/**
 * @brief Searches the sorted neighbors of the lower endpoint without scanning faces.
 * @param a First vertex of the requested feature.
 * @param b Second vertex of the requested feature.
 * @return True for an original polygon side in either direction.
 */
bool Analysis::HasEdge(uint32_t a, uint32_t b) const noexcept {
    const auto low  = std::min(a, b);
    const auto high = std::max(a, b);
    if (low == high || edge_starts_.empty() || high >= edge_starts_.size() - 1) {
        return false;
    }
    const auto first = edge_starts_[low];
    const auto count = edge_starts_[low + 1] - first;
    return std::ranges::binary_search(std::span(edge_ends_).subspan(first, count), high);
}

/**
 * @brief Builds defect groups and edge-connected selections in original numbering.
 * @param source Immutable polygon soup with optional padded corner slots.
 */
Analysis::Analysis(const Soup& source) : report_(Inspect(source)) {
    if (!report_.valid_) {
        return;
    }
    /*
     * Keep the original ranges so redundant and damaged faces remain selectable.
     * Bin sides by their lower endpoint. Sorting only the local fans keeps
     * the incident face lookup and interactive feature selection in one pass.
     */
    const auto sizes   = source.FacesVerticesCount().View();
    const auto starts  = source.FacesVerticesStart().View();
    const auto indices = source.FacesIndices().View();
    Indices    offsets(sizes.size());
    Indices    ranges(source.VerticesCount() + 1);
    uint32_t   cursor = 0;
    for (uint32_t face = 0; face < sizes.size(); ++face) {
        offsets[face] = starts.empty() ? cursor : starts[face];
        cursor        = offsets[face] + sizes[face];
    }

    const auto eachSide = [&](auto visit) {
        for (uint32_t face = 0; face < sizes.size(); ++face) {
            const auto ring = indices.subspan(offsets[face], sizes[face]);
            if (ring.empty()) {
                continue;
            }
            auto a = ring.back();
            for (auto b : ring) {
                visit(std::min(a, b), std::max(a, b), face);
                a = b;
            }
        }
    };
    eachSide([&](uint32_t low, uint32_t, uint32_t) { ++ranges[low]; });
    std::partial_sum(ranges.begin(), ranges.end(), ranges.begin());
    std::vector<Side> sides(ranges.back());
    eachSide(
        [&](uint32_t low, uint32_t high, uint32_t face) { sides[--ranges[low]] = {high, face}; });

    const auto fan = [&](uint32_t low) {
        return std::span(sides).subspan(ranges[low], ranges[low + 1] - ranges[low]);
    };
    const auto         endpoint = [](const Side& side) { return side[0]; };
    Detail::Components shells(sizes.size());
    edge_starts_.reserve(ranges.size());
    edge_ends_.reserve((sides.size() + report_.open_edges_.size()) / 2);
    for (uint32_t low = 0; low < source.VerticesCount(); ++low) {
        edge_starts_.push_back(edge_ends_.size());
        auto incident = fan(low);
        std::ranges::sort(incident, {}, endpoint);
        for (size_t i = 0, end = 0; i < incident.size(); i = end) {
            const auto high = incident[i][0];
            end             = i + 1;
            while (end < incident.size() && incident[end][0] == high) {
                ++end;
            }
            if (low != high) {
                edge_ends_.push_back(high);
                if (end == i + 2) {
                    shells.Join(incident[i][1], incident[i + 1][1]);
                }
            }
        }
    }
    edge_starts_.push_back(edge_ends_.size());

    shell_ids_.resize(sizes.size());
    for (uint32_t i = 0; i < sizes.size(); ++i) {
        const auto root = shells.Find(i);
        if (i == root) {
            shell_ids_[i] = shells_.size();
            shells_.emplace_back();
        }
        shell_ids_[i] = shell_ids_[root];
        shells_[shell_ids_[i]].push_back(i);
    }

    /*
     * Avoid a scan of the whole mesh per region. Each category joins only
     * its affected vertices, edges and faces. Preserve independent contact
     * groups already computed by the intersection index.
     */
    std::vector<Edge> neighbors;
    const auto        group = [&](Defect                    kind,
                           std::span<const Edge>     edges,
                           std::span<const uint32_t> vertices,
                           std::span<const uint32_t> faces) {
        if (edges.empty() && vertices.empty() && faces.empty()) {
            return;
        }
        Detail::Components connected(source.VerticesCount());
        for (auto [a, b] : edges) {
            connected.Join(a, b);
        }
        for (auto face : faces) {
            const auto ring = indices.subspan(offsets[face], sizes[face]);
            for (auto vertex : ring) {
                connected.Join(ring.front(), vertex);
            }
        }
        const auto begin = regions_.size();
        Indices    slots(source.VerticesCount(), UINT32_MAX);
        const auto get = [&](uint32_t id) -> Region& {
            auto& slot = slots[connected.Find(id)];
            if (slot == UINT32_MAX) {
                slot                            = regions_.size();
                regions_.emplace_back().defect_ = kind;
            }
            return regions_[slot];
        };
        if (!vertices.empty()) {
            std::vector<bool> selected(source.VerticesCount());
            for (auto vertex : vertices) {
                selected[vertex] = true;
                get(vertex).vertices_.push_back(vertex);
            }

            /*
             * A pinched vertex may have no bad edges at all. Include both fans
             * so a user can see and protect every polygon touching the pinch.
             */
            for (uint32_t face = 0; face < sizes.size(); ++face) {
                for (auto vertex : indices.subspan(offsets[face], sizes[face])) {
                    if (selected[vertex]) {
                        get(vertex).faces_.push_back(face);
                    }
                }
            }
        }
        for (auto [a, b] : edges) {
            auto&      region = get(a);
            const Edge key{std::min(a, b), std::max(a, b)};
            region.vertices_.insert(region.vertices_.end(), {a, b});
            region.edges_.push_back(key);
            for (const auto& side : std::ranges::equal_range(fan(key[0]), key[1], {}, endpoint)) {
                region.faces_.push_back(side[1]);
            }
        }
        for (auto face : faces) {
            const auto ring = indices.subspan(offsets[face], sizes[face]);
            if (ring.empty()) {
                regions_.emplace_back().defect_ = kind;
                regions_.back().faces_.push_back(face);
                continue;
            }
            auto& region = get(ring.front());
            region.faces_.push_back(face);
            region.vertices_.insert(region.vertices_.end(), ring.begin(), ring.end());
        }
        for (auto& region : std::span(regions_).subspan(begin)) {
            NormalizeSelection(region.vertices_);
            NormalizeSelection(region.edges_);
            NormalizeSelection(region.faces_);
            if (kind == Defect::OPENING) {
                neighbors.resize(source.VerticesCount());
                Trace(*this, region, neighbors);
            }
        }
    };
    group(Defect::OPENING, report_.open_edges_, {}, {});
    group(Defect::NON_MANIFOLD, report_.non_manifold_edges_, report_.non_manifold_vertices_, {});
    group(Defect::DEGENERATE, report_.degenerate_edges_, {}, report_.degenerate_faces_);
    group(Defect::REDUNDANT, {}, report_.coincident_vertices_, report_.duplicate_faces_);
    group(Defect::REDUNDANT, {}, report_.isolated_vertices_, {});
    group(Defect::ORIENTATION, report_.inconsistent_edges_, {}, report_.reversed_faces_);
    group(Defect::ORIENTATION, {}, {}, report_.unresolved_faces_);
    for (const auto& hit : report_.intersections_) {
        auto& region   = regions_.emplace_back();
        region.defect_ = Defect::INTERSECTION;
        region.faces_  = hit.faces_;
        for (auto face : hit.faces_) {
            const auto ring = indices.subspan(offsets[face], sizes[face]);
            region.vertices_.insert(region.vertices_.end(), ring.begin(), ring.end());
        }
        NormalizeSelection(region.vertices_);
    }
}

}
