/**
 * @file triangle-repair.cc
 * @brief Maintains triangle connectivity while removing and rebuilding local defect regions.
 */

#include "triangle-repair.h"

#include "components.h"
#include "face-split.h"
#include "repair.h"
#include "base/math/nearest.h"
#include "tessellation/quad-split.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <unordered_set>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Flips the longest internal edge of a thin ear inside one source polygon or hole patch.
 * @param map Candidate coordinates and degeneracy thresholds.
 * @param indices Triangle triples of one patch, in perimeter winding.
 * @param planarFlips Optional source edit counter. Source edits must be coplanar.
 * @param allowFlat Permit an exactly collinear input triangle in a verified planar pair.
 * @return False if the ear cannot be repaired without moving its boundary.
 */
bool StabilizePatch(
    const PolygonMap& map,
    Ring&             indices,
    size_t*           planarFlips = nullptr,
    bool              allowFlat   = false) {
    const auto point   = [&](uint32_t vertex) { return Point(map.points_[vertex]); };
    const auto squared = [](Point delta) { return glm::dot(delta, delta); };
    const auto floor   = indices.empty() ? map.length_ : map.Length(indices.front());
    const auto valid   = [&](Point a, Point b, Point c) {
        const auto longest = std::max({squared(a - b), squared(b - c), squared(c - a)});
        return squared(glm::cross(b - a, c - a)) >
               std::max(4 * map.area_ * map.area_, longest * floor * floor);
    };

    for (size_t first = 0; first < indices.size(); first += 3) {
        const auto corner = [&](size_t side) { return indices[first + side % 3]; };
        if (valid(point(corner(0)), point(corner(1)), point(corner(2)))) {
            continue;
        }

        size_t side = 0;
        for (size_t candidate = 1; candidate < 3; ++candidate) {
            if (squared(point(corner(candidate)) - point(corner(candidate + 1))) >
                squared(point(corner(side)) - point(corner(side + 1)))) {
                side = candidate;
            }
        }

        /*
         * Only the opposite use of this diagonal can be flipped. Both replacement
         * triangles must have positive area and follow the original patch normal.
         */
        const auto from  = corner(side);
        const auto to    = corner(side + 1);
        const auto tip   = corner(side + 2);
        bool       fixed = false;
        for (size_t other = 0; other < indices.size(); other += 3) {
            const auto adjacent = [&](size_t offset) { return indices[other + offset % 3]; };
            for (size_t edge = 0; edge < 3; ++edge) {
                if (adjacent(edge) != to || adjacent(edge + 1) != from) {
                    continue;
                }

                const auto  opposite = adjacent(edge + 2);
                const Point a = point(from), b = point(to), c = point(tip), d = point(opposite);
                const auto  normal = glm::cross(a - b, d - b);
                if (!valid(a, d, c) || !valid(d, b, c) ||
                    glm::dot(glm::cross(d - a, c - a), normal) <= 0 ||
                    glm::dot(glm::cross(b - d, c - d), normal) <= 0) {
                    return false;
                }
                if (planarFlips) {
                    /*
                     * Only coplanar source ears can change diagonals without
                     * changing the piecewise linear surface of a warped face.
                     */
                    const auto limit = 32 * std::numeric_limits<double>::epsilon() *
                                       glm::length(normal) * glm::length(c - b);
                    const auto original = glm::cross(b - a, c - a);
                    if (std::abs(glm::dot(c - b, normal)) > limit ||
                        (glm::dot(original, normal) <= 0 && !(allowFlat && original == Point(0)))) {
                        return false;
                    }
                    ++*planarFlips;
                }
                indices[first]     = from;
                indices[first + 1] = opposite;
                indices[first + 2] = tip;
                indices[other]     = opposite;
                indices[other + 1] = to;
                indices[other + 2] = tip;
                fixed              = true;
                break;
            }
            if (fixed) {
                break;
            }
        }
        if (!fixed) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Finds a consistent planar triangulation when one edge flip cannot help.
 * @param map Working positions and the original degeneracy bounds.
 * @param ring Unchanged perimeter of a cut or complete input polygon.
 * @param tolerance Maximum point distance to the fitted plane.
 * @param output Replaced only when every triangle passes the altitude and orientation tests.
 * @return True if an admissible triangulation exists within the local search budget.
 */
bool RetriangulatePlanar(const PolygonMap& map, const Ring& ring, double tolerance, Ring& output) {
    const auto size = ring.size();
    if (size < 4) {
        return false;
    }
    const auto point  = [&](size_t i) { return Point(map.points_[ring[i]]); };
    const auto origin = point(0);
    Point      normal(0);
    for (size_t i = 1; i + 1 < size; ++i) {
        normal += glm::cross(point(i) - origin, point(i + 1) - origin);
    }
    const auto length = glm::length(normal);
    if (!(length > 0)) {
        return false;
    }
    normal /= length;
    for (size_t i = 1; i < size; ++i) {
        if (std::abs(glm::dot(point(i) - origin, normal)) > tolerance) {
            return false;
        }
    }

    /*
     * A dense table for a large perimeter would consume quadratic memory.
     * Bisect on a balanced chord from the checked triangulation, then solve
     * each half independently. Only the complete verified pair is published.
     */
    constexpr size_t kDenseLimit = 64;
    const auto       floor       = map.Length(ring.front());
    if (size > kDenseLimit) {
        FaceSplit clip;
        Ring      triangles;
        clip.Split(map.points_, ring, triangles);
        if (triangles.size() != 3 * (size - 2)) {
            return false;
        }
        std::unordered_map<uint32_t, size_t> slots;
        slots.reserve(size);
        for (size_t i = 0; i < size; ++i) {
            slots.emplace(ring[i], i);
        }
        size_t first = 0, last = 0, balance = 0;
        for (size_t i = 0; i < triangles.size(); i += 3) {
            for (unsigned side = 0; side < 3; ++side) {
                const auto a = slots.at(triangles[i + side]);
                const auto b = slots.at(triangles[i + (side + 1) % 3]);
                if (a < b && std::min(b - a, size - (b - a)) > balance) {
                    balance = std::min(b - a, size - (b - a));
                    first   = a;
                    last    = b;
                }
            }
        }
        if (balance < size / 4) {
            return false;
        }
        Ring left(ring.begin() + first, ring.begin() + last + 1);
        Ring right(ring.begin() + last, ring.end());
        right.insert(right.end(), ring.begin(), ring.begin() + first + 1);
        Ring a, b;
        if (!RetriangulatePlanar(map, left, tolerance, a) ||
            !RetriangulatePlanar(map, right, tolerance, b)) {
            return false;
        }
        a.insert(a.end(), b.begin(), b.end());
        output = std::move(a);
        return true;
    }

    /*
     * A positive projected triangle at every interval gives a consistent
     * tiling of the simple ring. Maximize the smallest altitude across it.
     */
    const auto          key = [&](size_t a, size_t b) { return a * size + b; };
    std::vector<double> quality(size * size);
    Ring                split(size * size);
    for (size_t i = 1; i < size; ++i) {
        quality[key(i - 1, i)] = std::numeric_limits<double>::infinity();
    }
    for (size_t width = 2; width < size; ++width) {
        for (size_t i = 0; i + width < size; ++i) {
            const auto j = i + width;
            const auto a = point(i), b = point(j);
            for (size_t k = i + 1; k < j; ++k) {
                const auto bound = std::min(quality[key(i, k)], quality[key(k, j)]);
                if (bound <= quality[key(i, j)]) {
                    continue;
                }
                const auto c    = point(k);
                const auto area = glm::dot(normal, glm::cross(c - a, b - a));
                if (area <= 2 * map.area_) {
                    continue;
                }
                const auto longest =
                    std::max({glm::length(a - b), glm::length(a - c), glm::length(b - c)});
                const auto score = std::min(bound, area / longest);
                if (score > floor && score > quality[key(i, j)]) {
                    quality[key(i, j)] = score;
                    split[key(i, j)]   = k;
                }
            }
        }
    }
    if (!split[key(0, size - 1)]) {
        return false;
    }
    output.clear();
    const auto emit = [&](auto&& self, size_t a, size_t b) -> void {
        if (b <= a + 1) {
            return;
        }
        const auto k = split[key(a, b)];
        output.insert(output.end(), {ring[a], ring[k], ring[b]});
        self(self, a, k);
        self(self, k, b);
    };
    emit(emit, 0, size - 1);
    return true;
}

/**
 * @brief Rebuilds a complete source patch only when it is planar to input precision.
 * @param map Immutable model coordinates and source corner ranges.
 * @param group All triangles originally emitted for a single polygon.
 * @param output Receives the replacement triples only after the outline is verified.
 * @return Number of newly introduced diagonals, or zero if the patch cannot be restored.
 */
size_t RestorePlanarSource(const PolygonMap& map, std::span<const Polygon> group, Ring& output) {
    if (group.empty()) {
        return 0;
    }
    const auto owner = group.front().owner_;
    const auto size  = group.size() + 2;
    if (owner == UINT32_MAX || map.offsets_[owner + 1] - map.offsets_[owner] != size) {
        return 0;
    }

    Arena                  scratch;
    std::pmr::vector<Ring> pieces{scratch.Resource()};
    pieces.reserve(group.size());
    for (const auto& triangle : group) {
        pieces.push_back(triangle.ring_);
    }
    const auto perimeter = TracePerimeter(pieces);
    if (perimeter.size() != size) {
        return 0;
    }

    /*
     * A remote component may inflate the global tolerance. Restrict the new
     * diagonal choices to roundoff at the size of this particular face.
     */
    Bounds bounds;
    for (auto vertex : perimeter) {
        bounds.Extend(map.points_[vertex]);
    }
    const auto precision =
        2 * std::numeric_limits<float>::epsilon() * glm::length(bounds.high_ - bounds.low_);
    if (!RetriangulatePlanar(
            map, perimeter, std::min(precision, map.Length(perimeter.front())), output)) {
        return 0;
    }

    /*
     * Compare against the indexed source sides. A valid internal
     * diagonal occurs in both directions, so count each new pair only once.
     */
    const auto key = [](uint32_t u, uint32_t v) {
        return (uint64_t(std::min(u, v)) << 32) | std::max(u, v);
    };
    std::pmr::unordered_set<uint64_t> old(scratch.Resource());
    old.reserve(3 * pieces.size());
    for (const auto& triangle : pieces) {
        for (size_t i = 0; i < 3; ++i) {
            old.insert(key(triangle[i], triangle[(i + 1) % 3]));
        }
    }
    size_t changed = 0;
    for (size_t i = 0; i < output.size(); i += 3) {
        for (size_t side = 0; side < 3; ++side) {
            const auto a = output[i + side], b = output[i + (side + 1) % 3];
            if (a < b && !old.contains(key(a, b))) {
                ++changed;
            }
        }
    }
    return changed;
}

/**
 * @brief Extends a marked region by one edge-adjacent triangle ring per iteration.
 * @param map Triangulated working model.
 * @param selected Initial defect selection, updated in place.
 * @param blocked Protected faces and transverse cuts reserved for exterior reconstruction.
 * @param layers Number of additional rings.
 */
void Grow(
    const PolygonMap&        map,
    std::vector<bool>&       selected,
    const std::vector<bool>& blocked,
    unsigned                 layers) {
    if (!layers) {
        return;
    }

    /*
     * The closed candidate has two owners per edge. Store each pair once to avoid
     * repeatedly walking the full mesh for every triangle in the current selection.
     */
    Arena                                       scratch;
    std::pmr::unordered_map<uint64_t, uint32_t> owner{scratch.Resource()};
    std::vector<Edge>                           neighbors;
    owner.reserve(map.polygons_.size() * 3 / 2);
    const auto normal = [&](uint32_t face) {
        const auto& ring = map.polygons_[face].ring_;
        const Point a    = map.points_[ring[0]];
        return glm::cross(Point(map.points_[ring[1]]) - a, Point(map.points_[ring[2]]) - a);
    };
    for (uint32_t face = 0; face < map.polygons_.size(); ++face) {
        const auto& ring     = map.polygons_[face].ring_;
        auto        previous = ring.back();
        for (auto vertex : ring) {
            const uint64_t key =
                (uint64_t(std::min(vertex, previous)) << 32) | std::max(vertex, previous);
            const auto [entry, inserted] = owner.emplace(key, face);
            if (!inserted && !blocked[face] && !blocked[entry->second]) {
                /*
                 * Limit the expansion of a failed patch to smooth neighbors.
                 * Never propagate the selection over a crease of 45 degrees or more.
                 */
                const auto a = normal(entry->second), b = normal(face);
                const auto alignment = glm::dot(a, b);
                if (alignment > 0 && 2 * alignment * alignment > glm::dot(a, a) * glm::dot(b, b)) {
                    neighbors.push_back({entry->second, face});
                }
            }
            previous = vertex;
        }
    }

    for (unsigned layer = 0; layer < layers; ++layer) {
        const auto active = selected;
        for (const auto& [left, right] : neighbors) {
            if (active[left] || active[right]) {
                selected[left]  = true;
                selected[right] = true;
            }
        }
    }
}

/**
 * @brief Records twice the Euler characteristic per closed triangulated shell.
 * @param geometry Connected components before or after a local replacement.
 * @return Sorted values independent of vertex ids and component ordering.
 */
std::vector<int64_t> Topology(const Geometry& geometry) {
    std::vector<int64_t> values(geometry.volumes_.size());
    std::vector<bool>    used(geometry.points_.size());
    for (const auto& triangle : geometry.triangles_) {
        auto& value = values[geometry.shells_[triangle.owner_]];
        --value;
        for (auto vertex : triangle.vertices_) {
            if (!used[vertex]) {
                used[vertex] = true;
                value += 2;
            }
        }
    }
    std::ranges::sort(values);
    return values;
}

/**
 * @brief Requires erased corners and edge midpoints to stay close to the replacement surface.
 * @param erased Original triangles from the entire sequence of local excisions.
 * @param geometry Current checked replacement index.
 * @param options Fractional and absolute preservation limits.
 * @param tolerance Geometric resolution of this component.
 * @return False when the repair erased a measurable local feature.
 */
bool CoversPatch(
    std::span<const Positions> erased,
    const Geometry&            geometry,
    const Options&             options,
    double                     tolerance) {
    for (const auto& t : erased) {
        const auto length = std::min(
            {glm::distance(t[0], t[1]), glm::distance(t[1], t[2]), glm::distance(t[2], t[0])});
        const auto limit = std::min(
            options.max_deviation_, std::max(tolerance, options.max_local_motion_ * length));
        const auto near = [&](Point point) {
            Bounds box;
            box.Extend(point);
            bool covered = false;
            geometry.tree_.Overlap(box, limit, [&](uint32_t id) {
                if (!covered) {
                    const auto other = geometry.Get(id);
                    covered          = glm::distance(
                                  point,
                                  Math::Nearest::OnTriangle(point, other[0], other[1], other[2])) <=
                              limit;
                }
            });
            return covered;
        };
        for (size_t i = 0; i < 3; ++i) {
            if (!near(t[i]) || !near((t[i] + t[(i + 1) % 3]) * .5)) {
                return false;
            }
        }
        if (!near((t[0] + t[1] + t[2]) / 3.)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Prevents an excision from silently removing a complete independent part.
 * @param map Candidate before removing the selection.
 * @param geometry Shell assignment of each face.
 * @param selected Triangles marked for removal.
 * @param details Receives the number of removed triangles.
 * @return False if one or more shells would have no retained triangles.
 */
bool Excise(
    PolygonMap&              map,
    const Geometry&          geometry,
    const std::vector<bool>& selected,
    RepairDetails&           details) {
    std::vector<bool> retained(geometry.volumes_.size());
    for (size_t face = 0; face < selected.size(); ++face) {
        if (!selected[face]) {
            retained[geometry.shells_[face]] = true;
        }
    }
    if (std::ranges::find(retained, false) != retained.end()) {
        return false;
    }

    size_t written = 0;
    for (size_t face = 0; face < selected.size(); ++face) {
        if (!selected[face]) {
            if (written != face) {
                map.polygons_[written] = std::move(map.polygons_[face]);
            }
            ++written;
        }
    }
    details.excised_triangles_ += map.polygons_.size() - written;
    map.polygons_.resize(written);
    return true;
}

}

/**
 * @brief Replaces a thin triangle and one planar neighbor without deleting any sample.
 * @param map Candidate with intact source charts.
 * @param thin Defective triangle with an opposite neighbor on its longest side.
 * @param neighbor Sound triangle on the other side of the diagonal.
 * @return True only after confirming a planar, oriented and nondegenerate replacement pair.
 */
bool StabilizePair(PolygonMap& map, Polygon& thin, Polygon& neighbor) {
    /*
     * Only a single triangle per parent can borrow this other chart.
     * A face with multiple descendants retains its existing patch rules.
     */
    const auto eligible = [&](uint32_t owner) {
        return owner != UINT32_MAX && map.offsets_[owner + 1] - map.offsets_[owner] == 3 &&
               !map.paired_charts_.contains(owner);
    };
    if (thin.owner_ == neighbor.owner_ || !eligible(thin.owner_) || !eligible(neighbor.owner_)) {
        return false;
    }

    Ring patch;
    patch.reserve(6);
    patch.insert(patch.end(), thin.ring_.begin(), thin.ring_.end());
    patch.insert(patch.end(), neighbor.ring_.begin(), neighbor.ring_.end());
    size_t flips = 0;
    if (!StabilizePatch(map, patch, &flips, true) || flips != 1) {
        return false;
    }

    std::copy_n(patch.begin(), 3, thin.ring_.begin());
    std::copy_n(patch.begin() + 3, 3, neighbor.ring_.begin());
    map.paired_charts_.emplace(thin.owner_, neighbor.owner_);
    map.paired_charts_.emplace(neighbor.owner_, thin.owner_);
    return true;
}

/**
 * @brief Stabilizes thin ears in a private copy of one triangulated source face.
 * @param map Candidate positions and geometric limits.
 * @param group Contiguous triangles with the same original owner.
 * @return Committed diagonal count. Failed trials leave all triangles unchanged.
 */
size_t StabilizeSource(const PolygonMap& map, std::span<Polygon> group) {
    Arena scratch;
    Ring  indices{scratch.Resource()};
    indices.reserve(3 * group.size());
    for (const auto& polygon : group) {
        if (polygon.ring_.size() != 3) {
            return 0;
        }
        indices.insert(indices.end(), polygon.ring_.begin(), polygon.ring_.end());
    }
    size_t flips = 0;
    if (!StabilizePatch(map, indices, &flips) || !flips) {
        flips = RestorePlanarSource(map, group, indices);
        if (!flips) {
            return 0;
        }
    }
    auto start = indices.begin();
    for (auto& polygon : group) {
        std::copy_n(start, 3, polygon.ring_.begin());
        start += 3;
    }
    return flips;
}

/**
 * @brief Creates a triangle-only input before any vertex splitting, winding repair or welding.
 * @param source Immutable original buffers.
 * @param triangles Receives position and triangle incidence buffers only.
 * @param owners Original polygon for every generated triangle.
 * @param ancestry Original physical corner and texture ranges.
 * @param details Records how many polygons were converted.
 * @return False for invalid indices or an incomplete decomposition.
 */
bool Triangulate(
    const Soup&    source,
    Soup&          triangles,
    Ring&          owners,
    PolygonMap&    ancestry,
    RepairDetails& details) {
    if (!ancestry.ReadLayout(source)) {
        return false;
    }

    const auto sizes   = source.FacesVerticesCount().View();
    const auto starts  = source.FacesVerticesStart().View();
    const auto indices = source.FacesIndices().View();
    const auto points  = source.Vertices().View();

    /*
     * Keep physical corner slots, including chart gaps. Repeated consecutive
     * points cannot define an ear. Exclude only exact zero-length runs before
     * counting triangles, leaving short but nonzero edges for Normalize.
     */
    ancestry.offsets_.reserve(sizes.size() + 1);
    ancestry.source_faces_.reserve(sizes.size());
    ancestry.corners_.reserve(indices.size());
    size_t count = 0, polygons = 0, cursor = 0;
    auto   slivers = std::span<const uint32_t>(details.supported_slivers_);
    for (uint32_t face = 0; face < sizes.size(); ++face) {
        const auto size  = sizes[face];
        const auto first = starts.empty() ? cursor : starts[face];
        cursor           = first + size;
        if (!slivers.empty() && slivers.front() == face) {
            slivers = slivers.subspan(1);
            continue;
        }
        const auto begin    = ancestry.corners_.size();
        bool       retraced = false;
        for (auto slot = first; slot < cursor; ++slot) {
            const auto vertex = indices[slot];
            if (vertex >= points.size()) {
                return false;
            }
            if (size > 3 && slot > first && points[vertex] == points[indices[slot - 1]]) {
                continue;
            }
            const auto end = ancestry.corners_.size();
            if (end >= begin + 2 && indices[ancestry.corners_[end - 2]] == vertex) {
                retraced = true;
            }
            ancestry.corners_.push_back(slot);
        }
        if (size > 3 && ancestry.corners_.size() > begin + 1 &&
            points[indices[first]] == points[indices[ancestry.corners_.back()]]) {
            ancestry.corners_.pop_back();
        }
        /*
         * Keep the ancestry dense so every emitted face still contributes
         * exactly n-2 triangles. Original ids remain in source_faces_.
         */
        const auto end = ancestry.corners_.size();
        if (end >= begin + 4 &&
            (retraced || indices[ancestry.corners_[begin]] == indices[ancestry.corners_[end - 2]] ||
             indices[ancestry.corners_[begin + 1]] == indices[ancestry.corners_[end - 1]])) {
            ancestry.TrimSpurs(indices, begin, face);
        }
        const auto kept = ancestry.corners_.size() - begin;
        details.collapsed_edges_ += size - kept;
        if (kept < 3) {
            ancestry.corners_.resize(begin);
            continue;
        }
        ancestry.offsets_.push_back(begin);
        ancestry.source_faces_.push_back(face);
        count += kept - 2;
        polygons += kept > 3;
    }
    ancestry.offsets_.push_back(ancestry.corners_.size());
    if (!count || count >= UINT32_MAX / 3) {
        return false;
    }

    triangles = Soup(points.size(), 0, 0, 0, 0, 3 * count, 0, count, 0);
    std::ranges::copy(points, triangles.Vertices().Data());
    std::fill_n(triangles.FacesVerticesCount().Data(), count, 3);
    owners.reserve(count);

    /*
     * A rotated or reversed copy must use the first ring's actual diagonals.
     * On a warped surface, reordering corners before splitting can change its shape.
     * Each copy keeps its own provenance until the connectivity pass.
     */
    const auto capacity = RingCapacity(polygons);
    Arena      scratch(capacity * sizeof(uint64_t));
    RingIndex  rings(capacity, UINT64_MAX, scratch.Resource());
    FaceSplit  clip;
    Ring       emitted, compact;
    for (uint32_t face = 0; face < ancestry.source_faces_.size(); ++face) {
        const auto begin = ancestry.offsets_[face], end = ancestry.offsets_[face + 1];
        auto       ring = indices.subspan(ancestry.corners_[begin], end - begin);
        if (end - begin != sizes[ancestry.source_faces_[face]]) {
            compact.clear();
            for (auto slot = begin; slot < end; ++slot) {
                compact.push_back(indices[ancestry.corners_[slot]]);
            }
            ring = compact;
        }

        emitted.clear();
        const auto [owner, opposite] =
            ring.size() > 3 ? ancestry.IndexRing(indices, face, rings) : std::pair{face, false};
        if (owner != face) {
            /*
             * Each earlier n-gon contributed n-2 triangles. All its corners have
             * already been written, including padding-free source offsets.
             */
            const auto start = ancestry.offsets_[owner] - 2 * owner;
            const auto prior =
                triangles.FacesIndices().View().subspan(size_t(3) * start, 3 * (ring.size() - 2));
            emitted.assign(prior.begin(), prior.end());
            if (opposite) {
                for (size_t index = 0; index < emitted.size(); index += 3) {
                    std::swap(emitted[index + 1], emitted[index + 2]);
                }
            }
        } else if (ring.size() == 3) {
            emitted.assign(ring.begin(), ring.end());
        } else if (ring.size() == 4) {
            /*
             * Coincident planar copies with rotated or reversed winding must choose
             * the same diagonal. Keep the original diagonal convention on warped faces.
             */
            std::array<uint32_t, 4> quad;
            std::ranges::copy(ring, quad.begin());
            const Point origin = points[quad[0]];
            const Point normal =
                glm::cross(Point(points[quad[1]]) - origin, Point(points[quad[2]]) - origin);
            const auto fourth   = Point(points[quad[3]]) - origin;
            const auto roundoff = 32 * std::numeric_limits<double>::epsilon() *
                                  glm::length(normal) * glm::length(fourth);
            bool reverse = false;
            if (std::abs(glm::dot(normal, fourth)) <= roundoff) {
                std::rotate(quad.begin(), std::ranges::min_element(quad), quad.end());
                reverse = quad[1] > quad[3];
                if (reverse) {
                    std::swap(quad[1], quad[3]);
                }
            }
            emitted.resize(6);
            const auto written = XOS::TS::Detail::SplitQuad(
                points[quad[0]],
                points[quad[1]],
                points[quad[2]],
                points[quad[3]],
                quad.data(),
                emitted.data());
            emitted.resize(written);
            if (reverse && written == 6) {
                std::swap(emitted[1], emitted[2]);
                std::swap(emitted[4], emitted[5]);
            }
        } else {
            clip.Split(points, ring, emitted);
        }
        if (emitted.size() != 3 * (ring.size() - 2)) {
            return false;
        }
        std::ranges::copy(emitted, triangles.FacesIndices().Data() + 3 * owners.size());
        owners.insert(owners.end(), emitted.size() / 3, face);
        details.triangulated_faces_ += ring.size() > 3;
    }
    return owners.size() == count;
}

/**
 * @brief Restores the checked physical diagonal after the two halves of a quad flip.
 * @param source Original polygon coordinates and indices.
 * @param map Triangle candidate with polygon ancestry rebound.
 * @return False when a flipped quad has no valid split.
 */
bool RestoreDiagonals(const Soup& source, PolygonMap& map) {
    /*
     * Reversing a warped quad can change the rounding of a near tie between
     * diagonals. Re-evaluate that local choice in the repaired winding while
     * preserving both triangle owners and the split fan numbers.
     */
    FaceSplit split;
    Ring      indices;
    for (size_t face = 1; face < map.polygons_.size(); ++face) {
        auto& first  = map.polygons_[face - 1];
        auto& second = map.polygons_[face];
        if (first.owner_ != second.owner_ ||
            source.FacesVerticesCount()[map.source_faces_[first.owner_]] != 4) {
            continue;
        }

        const auto              start    = map.corners_[map.offsets_[first.owner_]];
        const auto              original = source.FacesIndices().View().subspan(start, 4);
        std::array<uint32_t, 4> corners;
        corners.fill(UINT32_MAX);
        bool flipped = false;
        for (const auto* triangle : {&first, &second}) {
            size_t previous = 4;
            for (auto vertex : triangle->ring_) {
                const auto slot = size_t(
                    std::ranges::find(original, map.source_vertices_[vertex]) - original.begin());
                if (slot >= 4 || (corners[slot] != UINT32_MAX && corners[slot] != vertex)) {
                    return false;
                }
                corners[slot] = vertex;
                flipped |= previous < 4 && (slot + 1) % 4 == previous;
                previous = slot;
            }
        }
        if (!flipped) {
            continue;
        }
        if (std::ranges::find(corners, UINT32_MAX) != corners.end()) {
            return false;
        }
        std::swap(corners[1], corners[3]);
        split.Split(map.points_, corners, indices);
        if (indices.size() != 6) {
            return false;
        }
        std::copy_n(indices.begin(), 3, first.ring_.begin());
        std::copy_n(indices.begin() + 3, 3, second.ring_.begin());
    }
    return true;
}

/**
 * @brief Splits only newly clipped patches into triangles while retaining corner provenance.
 * @param map Triangulated candidate with polygonal fragments from closure or intersection.
 * @return False for a patch without a complete checked split.
 */
bool SplitFragments(PolygonMap& map) {
    const auto count = map.polygons_.size();
    FaceSplit  clip;
    Ring       triangles;
    for (size_t face = 0; face < count; ++face) {
        const auto& ring = map.polygons_[face].ring_;
        if (ring.size() == 3) {
            continue;
        }
        if (ring.size() < 3) {
            return false;
        }

        clip.Split(map.points_, ring, triangles);
        if (triangles.size() != 3 * (ring.size() - 2)) {
            return false;
        }

        const auto owner = map.polygons_[face].owner_;
        if (!StabilizePatch(map, triangles) &&
            !RetriangulatePlanar(map, ring, map.Length(ring.front()), triangles)) {
            return false;
        }
        map.polygons_[face].ring_.assign(triangles.begin(), triangles.begin() + 3);
        for (size_t slot = 3; slot < triangles.size(); slot += 3) {
            map.polygons_.push_back({
                owner, {triangles[slot], triangles[slot + 1], triangles[slot + 2]}
            });
        }
    }
    return true;
}

/**
 * @brief Keeps the largest triangle component, breaking ties by earliest source slot.
 * @param map Working triangles with separated vertex fans.
 * @param details Receives the number of dropped components.
 */
void KeepLargest(PolygonMap& map, RepairDetails& details) {
    Components shells(map.points_.size());
    for (const auto& polygon : map.polygons_) {
        const auto& ring = polygon.ring_;
        shells.Join(ring[0], ring[1]);
        shells.Join(ring[1], ring[2]);
    }

    Ring   counts(map.points_.size());
    size_t components = 0;
    for (const auto& polygon : map.polygons_) {
        auto& size = counts[shells.Find(polygon.ring_.front())];
        components += size++ == 0;
    }
    if (components < 2) {
        return;
    }

    const auto largest = std::ranges::max_element(counts) - counts.begin();
    details.discarded_components_ += components - 1;
    std::erase_if(map.polygons_, [&](const Polygon& polygon) {
        return shells.Find(polygon.ring_.front()) != largest;
    });
}

/**
 * @brief Alternates selection, local excision, closure and a fresh contact search.
 * @param map Closed triangle candidate.
 * @param options Geometric limits and patch size budget.
 * @param policy Enabled repair stages.
 * @param geometry Current contact index, replaced after a completed pass.
 * @param details Selection and patch statistics for all attempts.
 * @return True only after every triangle has been retested.
 */
bool RepairPatches(
    PolygonMap&     map,
    const Options&  options,
    const Pipeline& policy,
    Geometry&       geometry,
    RepairDetails&  details) {
    if (!policy.repair_watertight_) {
        return false;
    }

    /*
     * Grow by zero, one and two rings within a round. The outer limit prevents
     * an ambiguous patch from cycling indefinitely between equivalent cuts.
     */
    std::vector<Positions> erased;
    const auto             topology = Topology(geometry);
    Ring                   degenerate;
    constexpr unsigned     kRounds   = 10;
    constexpr unsigned     kAttempts = 3;
    for (unsigned pass = 0; pass < kRounds * kAttempts; ++pass) {
        const auto        count = map.polygons_.size();
        std::vector<bool> selected(count), blocked(count);
        for (auto face : degenerate) {
            selected[face] = true;
        }
        for (auto [left, right] : geometry.pairs_) {
            const auto& a        = geometry.triangles_[left];
            const auto& b        = geometry.triangles_[right];
            const bool  adjacent = geometry.shells_[a.owner_] == geometry.shells_[b.owner_] &&
                                  std::ranges::any_of(a.vertices_, [&](uint32_t u) {
                                      return std::ranges::any_of(b.vertices_, [&](uint32_t v) {
                                          return map.points_[u] == map.points_[v];
                                      });
                                  });
            if (policy.keep_largest_component_ || adjacent) {
                selected[a.owner_] = selected[b.owner_] = true;
            } else {
                blocked[a.owner_] = blocked[b.owner_] = true;
            }
        }

        /*
         * A fold and a transverse penetration can occur on the same shell.
         * Reserve both sheets of every penetration for the material cut.
         */
        for (size_t face = 0; face < count; ++face) {
            const auto owner = map.polygons_[face].owner_;
            if (!options.protected_faces_.empty() && owner != UINT32_MAX &&
                std::ranges::find(options.protected_faces_, map.source_faces_[owner]) !=
                    options.protected_faces_.end()) {
                blocked[face] = true;
            }
            if (blocked[face]) {
                selected[face] = false;
            }
        }
        if (std::ranges::find(selected, true) == selected.end()) {
            return degenerate.empty();
        }
        Grow(map, selected, blocked, pass % kAttempts);
        if (!policy.keep_largest_component_) {
            for (size_t face = 0; face < count; ++face) {
                if (selected[face] && map.polygons_[face].owner_ != UINT32_MAX) {
                    erased.push_back(geometry.Get(geometry.offsets_[face]));
                }
            }
        }
        if (!Excise(map, geometry, selected, details)) {
            return false;
        }
        if (policy.keep_largest_component_) {
            KeepLargest(map, details);
        }

        RepairDetails repair;
        if (!Seal(map, options, true, repair) || !FillPatches(map)) {
            return false;
        }
        for (auto& rim : repair.inferred_rims_) {
            details.inferred_rims_.push_back(std::move(rim));
        }
        details.bridged_rims_ += repair.bridged_rims_;
        details.stitched_pairs_ += repair.stitched_pairs_;
        details.max_local_motion_ = std::max(details.max_local_motion_, repair.max_local_motion_);
        details.conformed_edges_ += repair.conformed_edges_;
        details.cap_sizes_.insert(
            details.cap_sizes_.end(), repair.cap_sizes_.begin(), repair.cap_sizes_.end());
        ++details.patch_passes_;

        geometry = {};
        Report scan;
        if (!geometry.Build(map, scan, ContactQuery::PAIRS) ||
            (!policy.keep_largest_component_ && Topology(geometry) != topology)) {
            return false;
        }
        /*
         * A replacement can create a new thin ear. Include that triangle in
         * the next neighborhood even when the contact index is already clear.
         */
        degenerate.assign(scan.degenerate_faces_.begin(), scan.degenerate_faces_.end());
        if (!CoversPatch(erased, geometry, options, map.length_)) {
            return false;
        }
        if (degenerate.empty() && !scan.degenerate_edges_.empty()) {
            return false;
        }
        if (geometry.pairs_.empty() && degenerate.empty()) {
            return true;
        }
    }
    return false;
}

}
