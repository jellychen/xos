/**
 * @file folds.cc
 * @brief Resolves independent polygon folds before reconstructing crossing shells.
 */

#include "repair.h"

#include "face-split.h"
#include "base/math/nearest.h"
#include "base/math/spatial/triangle-contact.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>
#include <utility>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

/**
 * @brief Stores two subrings and the exact triangles used to validate their shape.
 */
struct Split {
    /**
     * @brief First path between the two endpoints of the proposed chord.
     */
    Ring left_;

    /**
     * @brief Opposite path closing the original polygon.
     */
    Ring right_;

    /**
     * @brief Temporary contact primitives for the two paths in model coordinates.
     */
    std::vector<Triangle> triangles_;
};

/**
 * @brief Decomposes one side and retains the original boundary mask for contact tests.
 * @param map Unmodified vertex positions.
 * @param face Working polygon index.
 * @param path One of the two oriented cycles.
 * @param clip Reusable checked triangulator.
 * @param indices Reused corner buffer.
 * @param triangles Receives the decomposition of this path.
 * @return False if any triangle would be a sliver.
 */
bool Append(
    const PolygonMap&      map,
    uint32_t               face,
    const Ring&            path,
    FaceSplit&             clip,
    Ring&                  indices,
    std::vector<Triangle>& triangles) {
    clip.Split(map.points_, path, indices);
    if (indices.size() != (path.size() - 2) * 3) {
        return false;
    }
    const auto& original = map.polygons_[face].ring_;
    for (size_t i = 0; i < indices.size(); i += 3) {
        Triangle triangle{
            {indices[i], indices[i + 1], indices[i + 2]},
            face, 0
        };
        const Point a = map.points_[indices[i]], b = map.points_[indices[i + 1]],
                    c      = map.points_[indices[i + 2]];
        const auto normal  = glm::cross(b - a, c - a);
        const auto longest = std::max({glm::length(b - a), glm::length(c - b), glm::length(a - c)});
        if (glm::length(normal) <=
            std::max(2 * map.area_, longest * map.Length(original.front()))) {
            return false;
        }
        for (unsigned j = 0; j < 3; ++j) {
            const auto u = indices[i + (j + 1) % 3], v = indices[i + (j + 2) % 3];
            const auto slot = std::ranges::find(original, u) - original.begin();
            if (original[(slot + 1) % original.size()] == v) {
                triangle.edges_ |= 1u << j;
            }
        }
        triangles.push_back(triangle);
    }
    return true;
}

/**
 * @brief Measures the largest squared offset of edge midpoints and face centers.
 * @param map Shared points of the old and proposed decompositions.
 * @param from Faces to sample.
 * @param to Faces carrying the comparison surface.
 * @return Directional sampled error, used only for ranking valid alternatives.
 */
double
Deviation(const PolygonMap& map, std::span<const Triangle> from, std::span<const Triangle> to) {
    const auto point    = [&](uint32_t v) { return Point(map.points_[v]); };
    double     greatest = 0;
    const auto probe    = [&](Point p) {
        double nearest = std::numeric_limits<double>::infinity();
        for (const auto& candidate : to) {
            const auto& t = candidate.vertices_;
            const auto  q = Math::Nearest::OnTriangle(p, point(t[0]), point(t[1]), point(t[2]));
            nearest       = std::min(nearest, Math::Nearest::Squared(p - q));
            if (nearest <= greatest) {
                return;
            }
        }
        greatest = std::max(greatest, nearest);
    };
    for (const auto& triangle : from) {
        const auto& t = triangle.vertices_;
        const auto  a = point(t[0]), b = point(t[1]), c = point(t[2]);
        probe(a + ((b - a) + (c - a)) / 3.);
        probe((a + b) * .5);
        probe((b + c) * .5);
        probe((a + c) * .5);
    }
    return greatest;
}

/**
 * @brief Scores only candidates that clear their own shell and preserve every corner.
 * @param map Source points and tolerances.
 * @param split Proposed subrings decomposed with the production triangulator.
 * @param nearby Original or previously replaced triangles on the same shell.
 * @return Surface area, or infinity for an invalid intersection.
 */
double Cost(const PolygonMap& map, const Split& split, std::span<const Triangle> nearby) {
    const auto position = [&](uint32_t id) { return Point(map.points_[id]); };
    double     area     = 0;
    for (const auto& triangle : split.triangles_) {
        const auto intersects = [&](const Triangle& other) {
            return XOS::TS::Detail::TriangleContact::InvalidContact(triangle, other, position);
        };
        if (std::any_of(split.triangles_.data(), &triangle, intersects) ||
            std::ranges::any_of(nearby, intersects)) {
            return std::numeric_limits<double>::infinity();
        }
        const auto& v = triangle.vertices_;
        const auto  a = position(v[0]);
        area += glm::length(glm::cross(position(v[1]) - a, position(v[2]) - a));
    }
    return area;
}

}

/**
 * @brief Tests a single added chord per folded polygon using the current shell's local index.
 * @param map Candidate changed only after all successful replacements are known.
 * @param geometry Complete contact index for the current topology.
 * @param options Faces excluded from local changes.
 * @return Number of polygons subdivided into two validated rings.
 */
size_t UnfoldRegions(PolygonMap& map, const Geometry& geometry, const Options& options) {
    /*
     * Small rings can afford a complete search. For larger rings retain a
     * deterministic contact triangle to seed the bounded local search.
     */
    constexpr size_t                       kExhaustiveSides = 24;
    std::unordered_map<uint32_t, uint32_t> contact;
    Ring                                   faces;
    std::vector<Edge>                      pairs;
    for (const auto& pair : geometry.pairs_) {
        const auto a = geometry.triangles_[pair[0]].owner_, b = geometry.triangles_[pair[1]].owner_;
        if (geometry.shells_[a] != geometry.shells_[b]) {
            continue;
        }
        /*
         * A transverse cut through disjoint sheets must retain the exact
         * surface. Only adjacent folds may change their modeling diagonals.
         */
        const auto& left  = map.polygons_[a].ring_;
        const auto& right = map.polygons_[b].ring_;
        if (left.size() > kExhaustiveSides && right.size() > kExhaustiveSides) {
            const auto& tri = geometry.triangles_[pair[0]].vertices_;
            if (std::ranges::none_of(
                    tri, [&](auto v) { return std::ranges::find(right, v) != right.end(); })) {
                continue;
            }
        } else if (std::ranges::none_of(
                       left, [&](auto v) { return std::ranges::find(right, v) != right.end(); })) {
            continue;
        }
        if (left.size() > kExhaustiveSides) {
            contact.try_emplace(a, pair[0]);
        }
        if (right.size() > kExhaustiveSides) {
            contact.try_emplace(b, pair[1]);
        }
        pairs.push_back({std::min(a, b), std::max(a, b)});
    }
    if (pairs.empty()) {
        return 0;
    }
    std::ranges::sort(pairs);
    pairs.erase(std::unique(pairs.begin(), pairs.end()), pairs.end());
    Ring pending(map.polygons_.size());
    for (auto [a, b] : pairs) {
        for (auto face : {a, b}) {
            if (!pending[face]++) {
                faces.push_back(face);
            }
        }
    }
    std::ranges::sort(faces, [&](auto a, auto b) {
        return std::pair{map.polygons_[a].ring_.size(), a} <
               std::pair{map.polygons_[b].ring_.size(), b};
    });

    /*
     * The immutable triangle BVH covers unaffected faces. A second, sparse index
     * covers entire folded polygons, including parts their old triangles missed.
     * Changing a diagonal never enlarges a polygon's vertex bounds.
     */
    std::vector<Bounds> boxes(faces.size());
    Ring                slots(map.polygons_.size(), UINT32_MAX);
    std::vector<Ring>   partners(faces.size());
    for (uint32_t i = 0; i < faces.size(); ++i) {
        slots[faces[i]] = i;
        for (auto v : map.polygons_[faces[i]].ring_) {
            boxes[i].Extend(map.points_[v]);
        }
    }
    for (auto [a, b] : pairs) {
        partners[slots[a]].push_back(b);
        if (a != b) {
            partners[slots[b]].push_back(a);
        }
    }
    BoxTree regions;
    regions.Build(boxes);
    FaceSplit             clip;
    Ring                  indices;
    std::vector<Triangle> nearby;
    std::vector<Split>    replacements(faces.size());
    Split                 trial;
    size_t                accepted = 0;
    for (size_t i = 0; i < faces.size(); ++i) {
        const auto face           = faces[i];
        const auto& [owner, ring] = map.polygons_[face];
        const auto n              = ring.size();
        if (!pending[face] || n < 4 ||
            (owner != UINT32_MAX &&
             std::ranges::find(options.protected_faces_, map.source_faces_[owner]) !=
                 options.protected_faces_.end())) {
            continue;
        }

        nearby.clear();
        geometry.tree_.Overlap(boxes[i], 0, [&](uint32_t id) {
            const auto& other = geometry.triangles_[id];
            const auto  slot  = slots[other.owner_];
            if (other.owner_ != face && geometry.shells_[other.owner_] == geometry.shells_[face] &&
                (slot == UINT32_MAX || replacements[slot].triangles_.empty())) {
                nearby.push_back(other);
            }
        });
        regions.Overlap(boxes[i], 0, [&](uint32_t slot) {
            if (geometry.shells_[faces[slot]] == geometry.shells_[face]) {
                const auto& triangles = replacements[slot].triangles_;
                nearby.insert(nearby.end(), triangles.begin(), triangles.end());
            }
        });

        auto&      best  = replacements[i];
        const auto start = geometry.offsets_[face];
        const auto original =
            std::span(geometry.triangles_).subspan(start, geometry.offsets_[face + 1] - start);
        auto cost = std::pair{
            std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity()};
        /*
         * Evaluate each proposal against the same local obstacle set and
         * rank both directions of change before adding a single new chord.
         */
        const auto consider = [&](size_t a, size_t b) {
            if (a > b) {
                std::swap(a, b);
            }
            if (b - a < 2 || (!a && b == n - 1)) {
                return;
            }
            trial.left_.assign(ring.begin() + a, ring.begin() + b + 1);
            trial.right_.assign(ring.begin() + b, ring.end());
            trial.right_.insert(trial.right_.end(), ring.begin(), ring.begin() + a + 1);
            trial.triangles_.clear();
            if (!Append(map, face, trial.left_, clip, indices, trial.triangles_) ||
                !Append(map, face, trial.right_, clip, indices, trial.triangles_)) {
                return;
            }
            const auto area = Cost(map, trial, nearby);
            if (!std::isfinite(area)) {
                return;
            }
            const auto error = std::max(
                Deviation(map, original, trial.triangles_),
                Deviation(map, trial.triangles_, original));
            const auto score = std::pair{error, area};
            if (score < cost) {
                std::swap(best, trial);
                cost = score;
            }
        };
        if (n <= kExhaustiveSides) {
            for (size_t a = 0; a + 2 < n; ++a) {
                for (size_t b = a + 2; b < n; ++b) {
                    consider(a, b);
                }
            }
        } else {
            /*
             * On a large face use chords around the vertices of the actual
             * contact triangle. Try isolating an ear and splitting the face
             * across the fold without enumerating every pair of corners.
             */
            const auto seed = contact.find(face);
            if (seed == contact.end()) {
                continue;
            }
            for (auto vertex : geometry.triangles_[seed->second].vertices_) {
                const size_t slot = std::ranges::find(ring, vertex) - ring.begin();
                consider((slot + n - 1) % n, (slot + 1) % n);
                consider(slot, (slot + n / 2) % n);
                consider(slot, (slot + 2) % n);
                consider(slot, (slot + n - 2) % n);
            }
        }
        if (!best.triangles_.empty()) {
            ++accepted;
            for (auto partner : partners[i]) {
                --pending[partner];
            }
        }
    }

    for (size_t i = 0; i < faces.size(); ++i) {
        const auto& split = replacements[i];
        if (split.triangles_.empty()) {
            continue;
        }
        auto& polygon = map.polygons_[faces[i]];
        polygon.ring_.assign(split.left_.begin(), split.left_.end());
        map.polygons_.push_back(
            {polygon.owner_,
             Ring(split.right_.begin(), split.right_.end(), map.rings_->Resource())});
    }
    return accepted;
}

/**
 * @brief Reconsiders modeling diagonals when two input polygons emit the same triangle.
 * @param source Original polygon data before the triangles lost their shared boundaries.
 * @param options Protected faces and trimming tolerances.
 * @param ancestry Corner offsets of the initial decomposition, including duplicated rings.
 * @param triangles Temporary triangle stream, with owner slots and index counts unchanged.
 * @return Number of source decompositions replaced without changing positions or boundaries.
 */
size_t RepairSharedEars(
    const Soup&       source,
    const Options&    options,
    const PolygonMap& ancestry,
    Soup&             triangles) {
    PolygonMap atlas;
    Report     input;
    if (!atlas.Build(source, input, options)) {
        return 0;
    }
    Geometry geometry;
    Report   scan;
    if (!geometry.Build(atlas, scan, ContactQuery::PAIRS)) {
        return 0;
    }
    const auto count = atlas.polygons_.size();
    if (!UnfoldRegions(atlas, geometry, options)) {
        return 0;
    }

    /*
     * UnfoldRegions appends exactly one partner for each subdivided source.
     * Only write complete alternative triangulations back to their original
     * slots. Subsequent incidence checks still run entirely on triangles.
     */
    FaceSplit clip;
    Ring      indices, patch;
    size_t    repaired = 0;
    for (size_t face = count; face < atlas.polygons_.size(); ++face) {
        const auto owner      = atlas.polygons_[face].owner_;
        const auto sourceFace = atlas.source_faces_[owner];
        /*
         * Degenerate source rings can disappear before triangulation.
         * Map back to the dense parent slot before locating emitted triples.
         */
        const auto found = std::ranges::lower_bound(ancestry.source_faces_, sourceFace);
        if (found == ancestry.source_faces_.end() || *found != sourceFace) {
            continue;
        }
        const auto parent = size_t(found - ancestry.source_faces_.begin());
        const auto begin  = ancestry.offsets_[parent];
        const auto end    = ancestry.offsets_[parent + 1];
        patch.clear();
        for (auto part : {size_t(owner), face}) {
            clip.Split(atlas.points_, atlas.polygons_[part].ring_, indices);
            for (auto v : indices) {
                patch.push_back(atlas.source_vertices_[v]);
            }
        }
        if (patch.size() != 3 * (end - begin - 2)) {
            continue;
        }
        const auto start = 3 * size_t(begin - 2 * parent);
        std::ranges::copy(patch, triangles.FacesIndices().Data() + start);
        ++repaired;
    }
    return repaired;
}

}
