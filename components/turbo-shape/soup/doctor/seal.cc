/**
 * @file seal.cc
 * @brief Stitches opposing boundaries before filling residual holes with polygon caps.
 */

#include "repair.h"
#include "closure-plan.h"
#include "components.h"
#include "junctions.h"
#include "triangle-repair.h"
#include "base/math/nearest.h"

#include <algorithm>
#include <unordered_map>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Records both possible uses of an edge without accepting a third face.
 * @param map Current candidate.
 * @param openings Directed sides occupied by a single polygon.
 * @return False for a repeated direction or overused edge.
 */
bool Boundary(const PolygonMap& map, std::vector<Edge>& openings) {
    /*
     * Each closed edge consumes two corners. Allow for open rims before allocating
     * the buckets, since a rehash keeps both bucket arrays live until this phase ends.
     */
    const auto       expected   = map.corners_.size() / 2;
    const auto       capacity   = expected + expected / 8;
    constexpr size_t entryBytes = sizeof(std::pair<const uint64_t, unsigned>) + 3 * sizeof(void*);
    Arena            scratch(capacity * (entryBytes + 1));
    std::pmr::unordered_map<uint64_t, unsigned> uses{scratch.Resource()};
    uses.reserve(capacity);
    openings.clear();
    for (const auto& polygon : map.polygons_) {
        const auto& ring = polygon.ring_;
        auto        a    = ring.back();
        for (auto b : ring) {
            auto&      mask = uses[(uint64_t(std::min(a, b)) << 32) | std::max(a, b)];
            const auto bit  = a < b ? 1u : 2u;
            if (a == b || (mask & bit)) {
                return false;
            }
            mask |= bit;
            a = b;
        }
    }
    for (const auto& [key, mask] : uses) {
        const auto a = uint32_t(key >> 32), b = uint32_t(key);
        if (mask != 3) {
            openings.push_back(mask == 1 ? Edge{a, b} : Edge{b, a});
        }
    }
    std::ranges::sort(openings);
    return true;
}

/**
 * @brief Validates the surviving support of a fixed set of collapsed polygons.
 * @param map Original rings with unchanged corner order.
 * @param removed One bit per polygon, set only for the current removal batch.
 * @param first First polygon marked for removal.
 * @return False if a remnant would disappear without a surviving neighbor.
 */
bool Supported(const PolygonMap& map, const std::vector<bool>& removed, size_t first) {
    std::vector<bool> retained(map.points_.size());
    for (size_t face = 0; face < map.polygons_.size(); ++face) {
        if (!removed[face]) {
            for (auto vertex : map.polygons_[face].ring_) {
                retained[vertex] = true;
            }
        }
    }

    /*
     * An attached zero-area fin may be the only user of its tip after fan
     * separation. Removing it is safe only when the entire triangle lies
     * within tolerance of an existing side with two surviving incident faces.
     */
    const auto key = [&](uint32_t a, uint32_t b) {
        const auto from = map.source_vertices_[a], to = map.source_vertices_[b];
        return (uint64_t(std::min(from, to)) << 32) | std::max(from, to);
    };
    std::unordered_map<uint64_t, unsigned> anchors;
    for (size_t face = first; face < map.polygons_.size(); ++face) {
        if (!removed[face]) {
            continue;
        }
        const auto& ring = map.polygons_[face].ring_;
        if (std::ranges::all_of(ring, [&](auto vertex) { return retained[vertex]; })) {
            continue;
        }
        if (ring.size() != 3) {
            return false;
        }

        bool supported = false;
        for (size_t i = 0; i < 3; ++i) {
            const auto a = ring[i], b = ring[(i + 1) % 3], tip = ring[(i + 2) % 3];
            const auto origin   = Point(map.points_[a]);
            const auto axis     = Point(map.points_[b]) - origin;
            const auto delta    = Point(map.points_[tip]) - origin;
            const auto distance = glm::dot(axis, delta);
            const auto squared  = glm::dot(axis, axis);
            if (distance > 0 && distance < squared &&
                Math::Nearest::Squared(glm::cross(axis, delta)) <=
                    map.Length(a) * map.Length(a) * squared) {
                anchors.try_emplace(key(a, b), 0);
                supported = true;
                break;
            }
        }
        if (!supported) {
            return false;
        }
    }

    if (!anchors.empty()) {
        for (size_t face = 0; face < map.polygons_.size(); ++face) {
            if (removed[face]) {
                continue;
            }
            const auto& ring     = map.polygons_[face].ring_;
            auto        previous = ring.back();
            for (auto vertex : ring) {
                const auto edge = anchors.find(key(previous, vertex));
                if (edge != anchors.end()) {
                    ++edge->second;
                }
                previous = vertex;
            }
        }
        if (std::ranges::any_of(anchors, [](const auto& entry) { return entry.second != 2; })) {
            return false;
        }
    }

    return true;
}

/**
 * @brief Evaluates each geometric removal predicate once, then compacts in original order.
 * @param map Candidate retaining every original ring until the support check succeeds.
 * @param discard Predicate selecting collapsed or vanishing polygons.
 * @return False when the proposed removals would lose a feature or the entire model.
 */
template <class Predicate>
bool Discard(PolygonMap& map, Predicate discard) {
    auto&      polygons = map.polygons_;
    const auto found    = std::ranges::find_if(polygons, discard);
    if (found == polygons.end()) {
        return true;
    }

    /*
     * Only damaged inputs need a mask. Preserve the selection across the
     * support audit and compaction without recomputing areas and altitudes.
     */
    const size_t      first = found - polygons.begin();
    std::vector<bool> removed(polygons.size());
    removed[first] = true;
    for (size_t face = first + 1; face < polygons.size(); ++face) {
        removed[face] = discard(polygons[face]);
    }
    if (!Supported(map, removed, first)) {
        return false;
    }
    size_t written = first;
    for (size_t face = first + 1; face < polygons.size(); ++face) {
        if (!removed[face]) {
            polygons[written++] = std::move(polygons[face]);
        }
    }
    polygons.resize(written);
    return !map.polygons_.empty();
}

/**
 * @brief Applies a vertex identification and removes only consecutive repeated corners.
 * @param map Candidate polygon rings.
 * @param vertices Vertex equivalences.
 * @param original First generated cut vertex or the sentinel for ordinary seam operations.
 * @param anchors Optional measured representative per component for short-edge contractions.
 * @return False if a ring becomes pinched or an entire model collapses.
 */
bool Apply(
    PolygonMap&               map,
    Components&               vertices,
    size_t                    original = SIZE_MAX,
    std::span<const uint32_t> anchors  = {}) {
    Ring stamp(map.points_.size(), UINT32_MAX);
    for (uint32_t faceIndex = 0; faceIndex < map.polygons_.size(); ++faceIndex) {
        auto& ring = map.polygons_[faceIndex].ring_;
        for (auto& vertex : ring) {
            const auto root = vertices.Find(vertex);
            vertex          = anchors.empty() ? root : anchors[root];
        }
        ring.erase(std::unique(ring.begin(), ring.end()), ring.end());
        if (ring.size() > 1 && ring.front() == ring.back()) {
            ring.pop_back();
        }
        bool repeated = false;
        for (auto vertex : ring) {
            repeated |= stamp[vertex] == faceIndex;
            stamp[vertex] = faceIndex;
        }
        if (!repeated) {
            continue;
        }

        /*
         * A collapsed clipping sliver can retrace every side in reverse.
         * Remove it only if it has no source corners and cancels completely.
         * A genuine two-lobed pinch still fails the repeated-vertex check.
         */
        if (original == SIZE_MAX || ring.size() % 2 ||
            std::ranges::any_of(ring, [&](uint32_t v) { return v < original; })) {
            return false;
        }
        Ring walk;
        walk.reserve(ring.size());
        for (auto v : ring) {
            if (walk.size() >= 2 && walk[walk.size() - 2] == v) {
                walk.pop_back();
            } else {
                walk.push_back(v);
            }
        }
        if (walk.size() != 2) {
            return false;
        }
        ring.assign(walk.begin(), walk.end());
    }
    return Discard(map, [](const Polygon& polygon) { return polygon.ring_.size() < 3; });
}

/**
 * @brief Keeps the best supported existing endpoint instead of averaging a feature away.
 * @param map Private working rings, before any collapse.
 * @param vertices Equivalence classes of individually short edges.
 * @param options Feature locks and absolute fidelity limit.
 * @return False if a chain would carry any endpoint beyond the local length budget.
 */
bool ContractShortEdges(PolygonMap& map, Components& vertices, const Options& options) {
    /*
     * Prefer a locked endpoint, then the vertex used by more incident
     * polygons. A tie keeps the lowest original id. This preserves the
     * measured corner when a stray sample was imported before its neighbors.
     */
    Ring              support(map.points_.size());
    std::vector<bool> locked;
    if (!options.protected_faces_.empty()) {
        locked.resize(map.source_faces_.empty() ? 0 : size_t(map.source_faces_.back()) + 1);
        for (auto face : options.protected_faces_) {
            if (face < locked.size()) {
                locked[face] = true;
            }
        }
    }
    for (const auto& polygon : map.polygons_) {
        const bool fixed = !locked.empty() && locked[map.source_faces_[polygon.owner_]];
        for (auto vertex : polygon.ring_) {
            auto& weight = support[vertex];
            if (fixed) {
                weight = UINT32_MAX;
            } else if (weight != UINT32_MAX) {
                ++weight;
            }
        }
    }

    Ring anchors(support.size());
    for (uint32_t i = 0; i < support.size(); ++i) {
        const auto root = vertices.Find(i);
        if (i == root || support[i] > support[anchors[root]]) {
            anchors[root] = i;
        }
    }

    /*
     * Pairwise proximity is not transitive. Reject a connected sequence of
     * short edges spanning a resolved feature before rewriting any corner.
     */
    for (uint32_t i = 0; i < anchors.size(); ++i) {
        const auto kept = anchors[vertices.Find(i)];
        if (i != kept) {
            const double limit = std::min(map.Length(i), options.max_deviation_);
            const auto   delta = Point(map.points_[i]) - Point(map.points_[kept]);
            if (Math::Nearest::Squared(delta) > limit * limit) {
                return false;
            }
        }
    }
    return Apply(map, vertices, SIZE_MAX, anchors);
}

/**
 * @brief Searches only the longest sides of failing triangles for a measured alternative.
 * @param map Private oriented polygons.
 * @param thin Local area and altitude predicate with the component's length limit.
 * @return Number of diagonals changed in disjoint pairs.
 */
template <class Predicate>
size_t RepairFlatPairs(PolygonMap& map, Predicate thin) {
    /*
     * Request the opposite directed use of each bad side. Work and storage
     * stay local to damaged triangles even on a densely sampled solid.
     */
    const auto key = [](uint32_t a, uint32_t b) { return (uint64_t(a) << 32) | b; };
    std::unordered_map<uint64_t, uint32_t> pending;
    for (uint32_t face = 0; face < map.polygons_.size(); ++face) {
        const auto& polygon = map.polygons_[face];
        const auto& ring    = polygon.ring_;
        if (!thin(polygon, map.Length(ring.front()))) {
            continue;
        }
        double   longest = -1.;
        uint64_t side    = 0;
        for (unsigned i = 0; i < 3; ++i) {
            const auto a = ring[i], b = ring[(i + 1) % 3];
            const auto length =
                Math::Nearest::Squared(Point(map.points_[a]) - Point(map.points_[b]));
            if (length > longest) {
                longest = length;
                side    = key(b, a);
            }
        }
        pending.emplace(side, face);
    }
    if (pending.empty()) {
        return 0;
    }

    /*
     * Each pair is changed at most once. A new diagonal still participates
     * in the full incidence, contact and geometry audits before publication.
     */
    size_t flips = 0;
    for (auto& polygon : map.polygons_) {
        const auto& ring = polygon.ring_;
        if (ring.size() != 3 || thin(polygon, map.Length(ring.front()))) {
            continue;
        }
        for (unsigned i = 0; i < 3; ++i) {
            const auto hit = pending.find(key(ring[i], ring[(i + 1) % 3]));
            if (hit != pending.end() && StabilizePair(map, map.polygons_[hit->second], polygon)) {
                ++flips;
                break;
            }
        }
    }
    return flips;
}

/**
 * @brief Finds mutually nearest reversed edges, avoiding welds between closed thin walls.
 * @param map Working positions and polygons.
 * @param openings Oriented loose sides of the polygons.
 * @param distance Explicit endpoint gap, or zero for mutual component thresholds.
 * @param vertices Output vertex equivalences.
 * @return Number of mutually matched edge pairs.
 */
size_t Stitch(
    const PolygonMap&        map,
    const std::vector<Edge>& openings,
    double                   distance,
    Components&              vertices) {
    const auto          pos = [&](uint32_t vertex) { return Point(map.points_[vertex]); };
    std::vector<Bounds> ends(openings.size());
    for (size_t i = 0; i < ends.size(); ++i) {
        ends[i].Extend(pos(openings[i][1]));
    }
    BoxTree tree;
    tree.Build(ends);
    Ring match(openings.size(), UINT32_MAX);
    for (uint32_t i = 0; i < openings.size(); ++i) {
        const auto a = pos(openings[i][0]), b = pos(openings[i][1]);
        Bounds     query;
        query.Extend(a);
        double     best   = std::numeric_limits<double>::infinity();
        const auto radius = distance > 0 ? distance : 4 * map.Length(openings[i][0]);
        tree.Overlap(query, radius, [&](uint32_t j) {
            const auto   c = pos(openings[j][0]), d = pos(openings[j][1]);
            const double delta =
                std::max(Math::Nearest::Squared(c - b), Math::Nearest::Squared(d - a));
            if (i != j && glm::dot(b - a, d - c) < 0 && delta <= radius * radius && delta <= best) {
                match[i] = delta < best ? j : UINT32_MAX;
                best     = delta;
            }
        });
    }
    size_t matched = 0;
    for (uint32_t i = 0; i < match.size(); ++i) {
        const auto j = match[i];
        if (j < i && match[j] == i) {
            vertices.Join(openings[i][0], openings[j][1]);
            vertices.Join(openings[i][1], openings[j][0]);
            ++matched;
        }
    }
    return matched;
}

/**
 * @brief Continues two aligned edge chains through a gap in a warped quad strip.
 * @param map Working model with original sides and their traced caps.
 * @param firstCap First newly filled face.
 * @param details Receives actual output cap sizes.
 */
void RestoreStrips(PolygonMap& map, size_t firstCap, RepairDetails& details) {
    const auto count = map.polygons_.size();
    if (std::ranges::find(details.cap_sizes_, 6) == details.cap_sizes_.end()) {
        return;
    }

    /*
     * Index only the rim vertices of candidate strips. A chord needs support at
     * both ends from actual incident edges pointing away from the missing span.
     */
    Arena                                   scratch;
    std::pmr::unordered_map<uint32_t, Ring> incident{scratch.Resource()};
    for (size_t face = firstCap; face < count; ++face) {
        const auto& ring = map.polygons_[face].ring_;
        if (ring.size() == 6) {
            for (auto vertex : ring) {
                incident.try_emplace(vertex);
            }
        }
    }
    for (size_t face = 0; face < firstCap; ++face) {
        const auto& ring     = map.polygons_[face].ring_;
        auto        previous = ring.back();
        for (auto vertex : ring) {
            const auto entry = incident.find(previous);
            if (entry != incident.end()) {
                entry->second.push_back(vertex);
            }
            previous = vertex;
        }
    }

    const auto direction = [&](uint32_t start, uint32_t end) {
        return glm::normalize(Point(map.points_[end]) - Point(map.points_[start]));
    };
    for (size_t face = firstCap; face < count; ++face) {
        auto& ring = map.polygons_[face].ring_;
        if (ring.size() != 6) {
            continue;
        }
        const auto supported = [&](size_t side) {
            const auto vertex   = ring[side];
            const auto left     = ring[(side + 5) % 6];
            const auto right    = ring[(side + 1) % 6];
            const auto opposite = ring[(side + 3) % 6];
            if (glm::dot(direction(left, vertex), direction(vertex, right)) < .995) {
                return false;
            }
            return std::ranges::any_of(incident.at(vertex), [&](auto neighbor) {
                return neighbor != left && neighbor != right &&
                       glm::dot(direction(neighbor, vertex), direction(vertex, opposite)) > .995;
            });
        };
        for (size_t side = 0; side < 3; ++side) {
            if (!supported(side) || !supported(side + 3)) {
                continue;
            }
            std::rotate(ring.begin(), ring.begin() + side, ring.end());
            Ring second{ring[3], ring[4], ring[5], ring[0]};
            ring.resize(4);
            std::rotate(ring.begin(), std::ranges::min_element(ring), ring.end());
            std::rotate(second.begin(), std::ranges::min_element(second), second.end());
            map.polygons_.push_back({UINT32_MAX, std::move(second)});
            details.cap_sizes_[face - firstCap] = 4;
            details.cap_sizes_.push_back(4);
            break;
        }
    }
}

}

/**
 * @brief Collapses only new seam edges that become shorter than the output tolerance.
 * @param map Clipped working rings at the final coordinate precision.
 * @param original Number of working vertices before clipping.
 * @param details Receives the number of merged seam corners.
 * @return False on a pinched ring, deletion of an entire part or a transitive overrun.
 */
bool CollapseCuts(PolygonMap& map, size_t original, RepairDetails& details) {
    std::optional<Components> vertices;
    const auto                limit    = map.length_ * map.length_;
    const auto                distance = [&](uint32_t a, uint32_t b) {
        return Math::Nearest::Squared(Point(map.points_[a]) - Point(map.points_[b]));
    };
    for (const auto& polygon : map.polygons_) {
        const auto& ring = polygon.ring_;
        if (ring.size() < 3) {
            return false;
        }
        auto a = ring.back();
        for (auto b : ring) {
            if ((a >= original || b >= original) && distance(a, b) <= limit) {
                if (!vertices) {
                    vertices.emplace(map.points_.size());
                }
                const auto u = vertices->Find(a), v = vertices->Find(b);
                if (u != v) {
                    if (u < original && v < original) {
                        return false;
                    }
                    vertices->Join(u, v);
                    ++details.collapsed_edges_;
                }
            }
            a = b;
        }
    }
    if (!vertices) {
        return true;
    }
    for (uint32_t i = original; i < map.points_.size(); ++i) {
        const auto root = vertices->Find(i);
        if (distance(i, root) > limit) {
            return false;
        }
        if (root != i && root >= original) {
            const auto sample = map.cap_samples_.find(i);
            if (sample != map.cap_samples_.end()) {
                map.cap_samples_.try_emplace(root, sample->second);
            }
        }
    }
    return Apply(map, *vertices, original);
}

/**
 * @brief Collapses short edges and eliminates thin triangles before hole classification.
 * @param map Working mesh with separated fans.
 * @param options Relative quality target for generated triangles.
 * @param details Counters for topology edits.
 * @return False if contraction pinches a face or removes an isolated component.
 */
bool Normalize(PolygonMap& map, const Options& options, RepairDetails& details) {
    const auto                faceCount = map.polygons_.size();
    std::optional<Components> vertices;
    for (const auto& polygon : map.polygons_) {
        const auto floor    = map.Length(polygon.ring_.front());
        auto       previous = polygon.ring_.back();
        for (auto vertex : polygon.ring_) {
            if (Math::Nearest::Squared(Point(map.points_[vertex]) - Point(map.points_[previous])) <=
                floor * floor) {
                if (!vertices) {
                    vertices.emplace(map.points_.size());
                }
                if (vertices->Find(vertex) != vertices->Find(previous)) {
                    vertices->Join(vertex, previous);
                    ++details.collapsed_edges_;
                }
            }
            previous = vertex;
        }
    }
    if (vertices && !ContractShortEdges(map, *vertices, options)) {
        return false;
    }

    /*
     * Try to improve the altitude of generated ears at assembly scale before
     * testing actual degeneracy at part scale. A distant component alone
     * must never authorize deleting a measured edge.
     */
    double preferred = map.length_;
    if (details.triangulated_faces_) {
        Bounds scene;
        for (auto point : map.points_) {
            scene.Extend(point);
        }
        preferred = std::max(
            preferred, options.relative_tolerance_ * glm::length(scene.high_ - scene.low_));
    }
    const auto thin = [&](const Polygon& polygon, double length) {
        const auto& ring = polygon.ring_;
        if (ring.size() != 3) {
            return false;
        }
        const auto a = Point(map.points_[ring[0]]), b = Point(map.points_[ring[1]]),
                   c       = Point(map.points_[ring[2]]);
        const auto longest = std::max(
            {Math::Nearest::Squared(b - a),
             Math::Nearest::Squared(c - b),
             Math::Nearest::Squared(a - c)});
        return Math::Nearest::Squared(glm::cross(b - a, c - a)) <=
               std::max(4 * map.area_ * map.area_, longest * length * length);
    };

    /*
     * A thin internal ear of a sound end face must not become another opening.
     * Build a scratch patch only after finding a failing triangle. Source order
     * is still contiguous here, before any hole caps or cut fragments exist.
     */
    bool discard = false;
    for (size_t face = 0; face < map.polygons_.size(); ++face) {
        const auto& polygon = map.polygons_[face];
        if (!thin(polygon, std::max(preferred, map.Length(polygon.ring_.front())))) {
            continue;
        }
        if (!details.triangulated_faces_) {
            discard = true;
            break;
        }
        size_t begin = face, end = face + 1;
        while (begin && map.polygons_[begin - 1].owner_ == polygon.owner_) {
            --begin;
        }
        while (end < map.polygons_.size() && map.polygons_[end].owner_ == polygon.owner_) {
            ++end;
        }
        if (end - begin > 1) {
            auto group = std::span(map.polygons_).subspan(begin, end - begin);
            details.flipped_diagonals_ += StabilizeSource(map, group);
        }
        discard |= thin(polygon, map.Length(polygon.ring_.front()));
        face = end - 1;
    }
    if (discard) {
        details.flipped_diagonals_ += RepairFlatPairs(map, thin);
    }
    const bool retained = !discard || Discard(map, [&](const Polygon& polygon) {
        return thin(polygon, map.Length(polygon.ring_.front()));
    });
    details.removed_faces_ += faceCount - map.polygons_.size();
    return retained;
}

/**
 * @brief Stitches opposing boundary pairs before tracing each residual opening once.
 * @param map Private working polygons.
 * @param options Local repair limits.
 * @param enabled Whether to repair open boundaries.
 * @param details Counts incoming edges, stitched pairs and added caps.
 * @param guidance Optional policy for the initial closure only.
 * @return True for a closed edge pairing subject to final validation.
 */
bool Seal(
    PolygonMap&    map,
    const Options& options,
    bool           enabled,
    RepairDetails& details,
    ClosurePlan*   guidance) {
    std::vector<Edge> open;
    if (map.polygons_.empty() || !Boundary(map, open)) {
        return false;
    }
    details.boundary_edges_ = open.size();
    if (open.empty()) {
        return !guidance;
    }
    if (!enabled) {
        return false;
    }

    Components vertices(map.points_.size());
    const auto gap          = options.stitch_distance_;
    details.stitched_pairs_ = Stitch(map, open, gap, vertices);
    if (details.stitched_pairs_) {
        /*
         * Recheck transitive welds against every original incident side. A
         * chain of individually close seams must not consume a thin wall.
         */
        for (const auto& polygon : map.polygons_) {
            auto a = polygon.ring_.back();
            for (auto b : polygon.ring_) {
                const Point p = map.points_[a], q = map.points_[b];
                const auto  d = std::max(
                    glm::distance(p, Point(map.points_[vertices.Find(a)])),
                    glm::distance(q, Point(map.points_[vertices.Find(b)])));
                if (d > 0.) {
                    const auto length = glm::distance(p, q);
                    if (length <= 0 || d > (gap > 0 ? gap : 4 * map.Length(a)) ||
                        d > options.max_local_motion_ * length) {
                        return false;
                    }
                    details.max_local_motion_ = std::max(details.max_local_motion_, d / length);
                }
                a = b;
            }
        }
    }
    if (details.stitched_pairs_ && (!Apply(map, vertices) || !Boundary(map, open))) {
        return false;
    }

    /*
     * A branch in the boundary cannot be capped by guessing the order of its neighbors.
     */
    Ring next(map.points_.size(), UINT32_MAX);
    for (const auto& [a, b] : open) {
        if (next[b] != UINT32_MAX) {
            return false;
        }
        next[b] = a;
    }
    /*
     * Different vertex fans can meet where two missing patches touch at one
     * original corner. Trace a simple-cycle stack in original vertex numbers.
     * Only reunite split copies on this very walk and at identical coordinates.
     */
    const auto firstCap = map.polygons_.size();
    Ring       position;
    if (details.split_vertices_) {
        position.resize(*std::ranges::max_element(map.source_vertices_) + size_t(1), UINT32_MAX);
    }
    Junctions  junctions;
    bool       reunited = false;
    const auto append   = [&](Ring cap) {
        if (cap.size() < 3) {
            return false;
        }
        if (junctions.Collect(map, cap)) {
            return true;
        }
        if (options.max_hole_edges_ && cap.size() > options.max_hole_edges_) {
            return false;
        }
        std::rotate(cap.begin(), std::ranges::min_element(cap), cap.end());
        details.cap_sizes_.push_back(cap.size());
        map.polygons_.push_back({UINT32_MAX, std::move(cap)});
        return true;
    };

    for (const auto& edge : open) {
        const auto start = edge[1];
        if (next[start] == UINT32_MAX) {
            continue;
        }
        Ring cap;
        auto vertex = start;
        do {
            if (vertex == UINT32_MAX || next[vertex] == UINT32_MAX) {
                return false;
            }

            if (!position.empty()) {
                const auto source   = map.source_vertices_[vertex];
                const auto previous = position[source];
                if (previous != UINT32_MAX) {
                    const auto twin = cap[previous];
                    if (map.points_[twin] != map.points_[vertex] ||
                        !append(Ring(cap.begin() + previous, cap.end()))) {
                        return false;
                    }
                    vertices.Join(twin, vertex);
                    reunited = true;
                    for (size_t slot = previous; slot < cap.size(); ++slot) {
                        position[map.source_vertices_[cap[slot]]] = UINT32_MAX;
                    }
                    cap.resize(previous);
                }
                position[source] = cap.size();
            }
            cap.push_back(vertex);
            vertex = std::exchange(next[vertex], UINT32_MAX);
        } while (vertex != start);

        if (!position.empty()) {
            for (auto corner : cap) {
                position[map.source_vertices_[corner]] = UINT32_MAX;
            }
        }
        if (!append(std::move(cap))) {
            return false;
        }
    }

    /*
     * Reuniting fans affects original faces as well as caps. Verify incidence now,
     * then run the independent fan, area and contact checks on the final buffers.
     */
    if (!junctions.Apply(map, firstCap, details) || (reunited && !Apply(map, vertices))) {
        return false;
    }
    if ((reunited || details.conformed_edges_) && (!Boundary(map, open) || !open.empty())) {
        return false;
    }
    if (map.polygons_.size() != firstCap + details.cap_sizes_.size()) {
        return false;
    }
    /*
     * Keep original selections available for review even when the user asks
     * for measured surfaces only and the candidate will be discarded.
     */
    for (size_t face = firstCap; face < map.polygons_.size(); ++face) {
        auto& source = details.inferred_rims_.emplace_back();
        source.reserve(map.polygons_[face].ring_.size());
        for (auto vertex : map.polygons_[face].ring_) {
            source.push_back(map.source_vertices_[vertex]);
        }
    }
    details.inferred_surface_ = !details.inferred_rims_.empty();
    /*
     * Keep explicitly assigned cycles out of automatic pairing and profile
     * recovery. Subsequent triangle excision must not replay these edits.
     */
    std::vector<Polygon> selected;
    if (guidance && !guidance->Apply(map, firstCap, details, selected)) {
        return false;
    }
    if (details.cap_sizes_.size() > 1 && !BridgeRims(map, firstCap, details)) {
        return false;
    }
    RestoreProfiles(map, firstCap, next, open, details);
    RestoreStrips(map, firstCap, details);
    for (auto& patch : selected) {
        details.cap_sizes_.push_back(patch.ring_.size());
        map.polygons_.push_back(std::move(patch));
    }
    return true;
}

}
