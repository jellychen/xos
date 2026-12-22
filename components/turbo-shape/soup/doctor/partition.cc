/**
 * @file partition.cc
 * @brief Separates doubled interior partitions from repeated exterior mesh sheets.
 */

#include "polygon-map.h"

#include "components.h"

#include <algorithm>
#include <unordered_map>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Counts original and distinct incident polygons on one repeated ring edge.
 */
struct PartitionEdge {
    /**
     * @brief Number of unique cyclic rings meeting the edge, regardless of winding.
     */
    uint32_t distinct_ = 0;

    /**
     * @brief Additional occurrences of those rings in the source.
     */
    uint32_t copies_ = 0;

    /**
     * @brief First ring incident to this edge with a reverse copy, if present.
     */
    uint32_t first_ = UINT32_MAX;

    /**
     * @brief Number of distinct incident rings with opposing copies.
     */
    uint32_t paired_ = 0;
};

}

/**
 * @brief Uses a sparse incidence index to distinguish internal walls from extra face copies.
 * @param indices Original vertex slots.
 * @param duplicates Pairs of normalized face number and opposite-winding flag.
 * @param map Unique rings to compact in place.
 * @param report Original edges with excess incidence, including removed copies.
 */
void RemoveWalls(
    std::span<const uint32_t> indices,
    const std::vector<Edge>&  duplicates,
    PolygonMap&               map,
    Report&                   report) {
    /*
     * Index only edges belonging to repeated rings. The two counts distinguish actual
     * sheet incidence from the multiplicity of an exported face.
     */
    Arena                                            scratch;
    std::pmr::unordered_map<uint64_t, PartitionEdge> uses{scratch.Resource()};
    const auto                                       visit = [&](uint32_t face, auto&& consume) {
        const auto begin    = map.offsets_[face];
        const auto end      = map.offsets_[face + 1];
        auto       previous = indices[map.corners_[end - 1]];
        for (auto slot = begin; slot < end; ++slot) {
            const auto     vertex = indices[map.corners_[slot]];
            const uint64_t key =
                (uint64_t(std::min(previous, vertex)) << 32) | std::max(previous, vertex);
            consume(key);
            previous = vertex;
        }
    };
    std::vector<bool> paired(map.source_faces_.size());
    for (const auto& [face, opposite] : duplicates) {
        if (opposite) {
            paired[face] = true;
        }
        visit(face, [&](uint64_t key) { ++uses[key].copies_; });
    }

    /*
     * Connect all candidate facets through their shared sides. A diagonal or
     * center fan has no exterior neighbors and cannot be decided in isolation.
     */
    Components                                      patches(paired.size());
    std::pmr::vector<std::pair<uint64_t, uint32_t>> shared{scratch.Resource()};
    for (uint32_t face = 0; face < paired.size(); ++face) {
        visit(face, [&](uint64_t key) {
            const auto found = uses.find(key);
            if (found == uses.end()) {
                return;
            }

            auto& edge = found->second;
            ++edge.distinct_;
            if (paired[face]) {
                if (edge.paired_++ == 0) {
                    edge.first_ = face;
                } else {
                    shared.emplace_back(key, face);
                }
            }
        });
    }

    /*
     * Do not join two sheets through an edge with a third distinct face.
     * An accidental reversed skin copy would connect independent partitions.
     */
    for (const auto& [key, face] : shared) {
        const auto& edge = uses.at(key);
        if (edge.distinct_ == 2) {
            patches.Join(edge.first_, face);
        }
    }

    /*
     * A real divider has two exterior neighbors on its perimeter. One
     * missing neighbor is admissible only when the original open edges
     * already trace the rest of a single hole between its two endpoints.
     */
    std::vector<uint32_t>                   perimeter(paired.size());
    std::vector<bool>                       ambiguous(paired.size());
    std::pmr::unordered_map<uint32_t, Edge> gaps{scratch.Resource()};
    for (const auto& [key, edge] : uses) {
        if (edge.distinct_ + edge.copies_ > 2) {
            report.non_manifold_edges_.push_back({uint32_t(key >> 32), uint32_t(key)});
        }
        if (!edge.paired_) {
            continue;
        }
        const auto root = patches.Find(edge.first_);
        if (edge.paired_ == 1 && edge.distinct_ == 3) {
            ++perimeter[root];
        } else if (edge.paired_ == 1 && edge.distinct_ == 2) {
            const Edge gap{uint32_t(key >> 32), uint32_t(key)};
            if (!gaps.emplace(root, gap).second) {
                ambiguous[root] = true;
            }
        } else if (edge.paired_ > 1 && edge.distinct_ == 3) {
            continue;
        } else if (edge.paired_ != 2 || edge.distinct_ != 2) {
            ambiguous[root] = true;
        }
    }

    if (!gaps.empty()) {
        /*
         * Follow only unpaired single-use sides. Degree checks exclude a branch,
         * two unrelated holes and chains that continue through either endpoint.
         */
        std::pmr::unordered_map<uint32_t, Ring>     paths{scratch.Resource()};
        std::pmr::unordered_map<uint64_t, unsigned> incidence{scratch.Resource()};
        for (uint32_t face = 0; face < paired.size(); ++face) {
            visit(face, [&](uint64_t key) { ++incidence[key]; });
        }
        for (const auto& [key, count] : incidence) {
            if (count == 1) {
                const auto a = uint32_t(key >> 32), b = uint32_t(key);
                paths[a].push_back(b);
                paths[b].push_back(a);
            }
        }
        const auto closes = [&](uint32_t from, uint32_t to) {
            const auto start = paths.find(from);
            if (start == paths.end() || start->second.size() != 1) {
                return false;
            }
            auto previous = from, vertex = start->second.front();
            while (vertex != to) {
                const auto it = paths.find(vertex);
                if (it == paths.end() || it->second.size() != 2) {
                    return false;
                }
                const auto& neighbors = it->second;
                const auto  next      = neighbors[0] == previous ? neighbors[1] : neighbors[0];
                previous              = vertex;
                vertex                = next;
            }
            return paths.at(to).size() == 1;
        };
        for (const auto& [root, gap] : gaps) {
            if (perimeter[root] < 2 || !closes(gap[0], gap[1])) {
                ambiguous[root] = true;
            }
        }
    }

    /*
     * At a branching edge, only one patch may have a supported perimeter.
     * Ambiguous ties keep both skins for the ordinary fan checks.
     */
    for (const auto& [key, face] : shared) {
        const auto& edge = uses.at(key);
        if (edge.distinct_ == 2) {
            continue;
        }
        const auto a = patches.Find(edge.first_), b = patches.Find(face);
        if (edge.distinct_ != 3 || edge.paired_ != 2 || a == b ||
            (perimeter[a] && !ambiguous[a] && perimeter[b] && !ambiguous[b])) {
            ambiguous[a] = ambiguous[b] = true;
        }
    }

    /*
     * Compact source face numbers and original corner slots together so UV
     * charts retain their physical source offsets after partition removal.
     */
    size_t writtenFaces   = 0;
    size_t writtenCorners = 0;
    for (size_t face = 0; face < map.source_faces_.size(); ++face) {
        const auto root = patches.Find(face);
        if (perimeter[root] && !ambiguous[root]) {
            continue;
        }
        const auto first                  = map.offsets_[face];
        const auto end                    = map.offsets_[face + 1];
        map.offsets_[writtenFaces]        = writtenCorners;
        map.source_faces_[writtenFaces++] = map.source_faces_[face];
        for (auto slot = first; slot < end; ++slot) {
            map.corners_[writtenCorners++] = map.corners_[slot];
        }
    }
    map.source_faces_.resize(writtenFaces);
    map.corners_.resize(writtenCorners);
    map.offsets_.resize(writtenFaces + 1);
    map.offsets_.back() = writtenCorners;
}

}
