/**
 * @file diagonal.cc
 * @brief Clears a localized fold by changing internal diagonals without moving vertices.
 */

#include "repair.h"

#include <algorithm>

namespace XOS::TS::SoupDoctor::Detail {
namespace {

using Corners = std::array<uint32_t, 3>;

/**
 * @brief Replaces a shared diagonal only when the oriented quadrilateral supports the other one.
 * @param map Immutable vertex positions.
 * @param left First triangle, replaced on success.
 * @param right Second triangle, replaced on success.
 * @return False for a boundary, repeated corner or inverted new triangle.
 */
bool Flip(const PolygonMap& map, Corners& left, Corners& right) {
    /*
     * The shared side must have opposite directions. Preserve the four outer
     * edges and test both replacements against the oriented area of the patch.
     */
    const auto point = [&](uint32_t vertex) { return Point(map.points_[vertex]); };
    for (size_t i = 0; i < 3; ++i) {
        const auto a = left[i], b = left[(i + 1) % 3], c = left[(i + 2) % 3];
        for (size_t j = 0; j < 3; ++j) {
            if (right[j] != b || right[(j + 1) % 3] != a) {
                continue;
            }
            const auto d      = right[(j + 2) % 3];
            const auto axis   = point(d) - point(c);
            const auto first  = glm::cross(point(a) - point(c), axis);
            const auto second = glm::cross(axis, point(b) - point(c));
            const auto normal = first + second;
            if (glm::dot(first, normal) <= 0 || glm::dot(second, normal) <= 0) {
                return false;
            }
            left  = {c, a, d};
            right = {c, d, b};
            return true;
        }
    }
    return false;
}

/**
 * @brief Limits total mesh rechecks, including failed branches across multiple folds.
 */
struct Attempts {
    /**
     * @brief Borrowed policy used to exclude locked polygon owners.
     */
    const Options& options_;

    /**
     * @brief Remaining trial builds over the whole call.
     */
    unsigned remaining_ = 6;

    /**
     * @brief Replacements in the successful branch only.
     */
    size_t accepted_ = 0;
};

/**
 * @brief Tries the neighboring triangles of either participant in the first remaining contact.
 * @param map Unpublished polygon rings.
 * @param geometry All contact pairs in the current triangulation.
 * @param attempts Shared validation budget and progress for all branches.
 * @return True only after the entire mesh is clear.
 */
bool Search(PolygonMap& map, Geometry& geometry, Attempts& attempts);

/**
 * @brief Checks the new diagonal against every neighboring face, including remote shells.
 * @param map Candidate containing temporary local edits.
 * @param geometry Replaced only after complete clearance.
 * @param attempts Shared trial budget and accepted flip count.
 * @return True only for a fully decomposed, nondegenerate and contact-free candidate.
 */
bool Accept(PolygonMap& map, Geometry& geometry, Attempts& attempts) {
    --attempts.remaining_;
    Geometry trial;
    Report   scan;
    if (!trial.Build(map, scan, ContactQuery::PAIRS) ||
        trial.pairs_.size() >= geometry.pairs_.size() || !scan.degenerate_faces_.empty() ||
        !scan.degenerate_edges_.empty()) {
        return false;
    }

    /*
     * A second fold may share a triangle with the first. Rebuild its adjacency
     * after the edit, and unwind the whole branch unless every contact clears.
     */
    if (!trial.pairs_.empty() && !Search(map, trial, attempts)) {
        return false;
    }
    ++attempts.accepted_;
    geometry = std::move(trial);
    return true;
}

/**
 * @brief Tries an internal diagonal of one source polygon or a newly filled patch.
 * @param map Mutable candidate, restored on failure.
 * @param geometry Current checked triangle stream and contact index.
 * @param first Index of one incident triangle.
 * @param second Index of the other incident triangle.
 * @param attempts Shared trial budget and accepted flip count.
 * @return True when all contacts were resolved without moving any vertex.
 */
bool TryFlip(
    PolygonMap& map,
    Geometry&   geometry,
    uint32_t    first,
    uint32_t    second,
    Attempts&   attempts) {
    const auto& a     = geometry.triangles_[first];
    const auto& b     = geometry.triangles_[second];
    const auto  owner = map.polygons_[a.owner_].owner_;
    if (map.polygons_[b.owner_].owner_ != owner) {
        return false;
    }

    auto left = a.vertices_, right = b.vertices_;
    if (!Flip(map, left, right)) {
        return false;
    }

    if (a.owner_ != b.owner_) {
        /*
         * Explicit triangles may share provenance after the triangle strategy
         * splits one polygon. Never flip across a real edge of unrelated faces.
         */
        auto& x = map.polygons_[a.owner_].ring_;
        auto& y = map.polygons_[b.owner_].ring_;
        if (x.size() != 3 || y.size() != 3) {
            return false;
        }
        std::ranges::copy(left, x.begin());
        std::ranges::copy(right, y.begin());
        if (Accept(map, geometry, attempts)) {
            return true;
        }
        std::ranges::copy(a.vertices_, map.polygons_[a.owner_].ring_.begin());
        std::ranges::copy(b.vertices_, map.polygons_[b.owner_].ring_.begin());
        return false;
    }

    /*
     * Only the folded polygon is materialized. All its other provisional
     * triangles keep their previous diagonals and the original chart owner.
     */
    const auto size     = map.polygons_.size();
    const auto face     = a.owner_;
    auto       previous = std::move(map.polygons_[face].ring_);
    auto*      storage  = map.rings_->Resource();
    map.polygons_[face].ring_.assign(left.begin(), left.end());
    for (auto id = geometry.offsets_[face]; id < geometry.offsets_[face + 1]; ++id) {
        if (id == first) {
            continue;
        }
        const auto& vertices = id == second ? right : geometry.triangles_[id].vertices_;
        map.polygons_.push_back({owner, Ring(vertices.begin(), vertices.end(), storage)});
    }
    if (Accept(map, geometry, attempts)) {
        return true;
    }
    map.polygons_.resize(size);
    map.polygons_[face].ring_ = std::move(previous);
    return false;
}

/**
 * @brief Tries the neighboring triangles of either participant in the first remaining contact.
 * @param map Unpublished polygon rings.
 * @param geometry All contact pairs in the current triangulation.
 * @param attempts Shared validation budget and progress for all branches.
 * @return True only after the entire mesh is clear.
 */
bool Search(PolygonMap& map, Geometry& geometry, Attempts& attempts) {
    if (!attempts.remaining_) {
        return false;
    }

    /*
     * Prefer a neighbor implicated in the same crossing. A fold may also
     * intersect only one of the two triangles adjacent to the bad diagonal.
     */
    const auto initial = geometry.pairs_.front();
    for (auto first : initial) {
        const auto face  = geometry.triangles_[first].owner_;
        const auto owner = map.polygons_[face].owner_;
        const auto locks = attempts.options_.protected_faces_;
        if (owner != UINT32_MAX &&
            std::ranges::find(locks, map.source_faces_[owner]) != locks.end()) {
            continue;
        }

        /*
         * For an intact polygon, all possible neighbors are in its triangle range.
         * Explicit fragments may be stored anywhere in the working mesh.
         */
        const bool intact = map.polygons_[face].ring_.size() > 3;
        const auto begin  = intact ? geometry.offsets_[face] : 0u;
        const auto end    = intact ? geometry.offsets_[face + 1] : geometry.triangles_.size();
        std::array<uint32_t, 3> adjacent{};
        size_t                  count = 0;
        for (uint32_t id = begin; id < end && count < adjacent.size(); ++id) {
            const auto& other = geometry.triangles_[id];
            if (id == first || map.polygons_[other.owner_].owner_ != owner) {
                continue;
            }
            const auto& vertices = geometry.triangles_[first].vertices_;
            const auto  shared   = std::ranges::count_if(other.vertices_, [&](auto v) {
                return std::ranges::find(vertices, v) != vertices.end();
            });
            if (shared == 2) {
                adjacent[count++] = id;
            }
        }
        std::partition(adjacent.begin(), adjacent.begin() + count, [&](auto id) {
            return std::ranges::any_of(
                geometry.pairs_, [&](const Edge& pair) { return pair[0] == id || pair[1] == id; });
        });
        for (size_t i = 0; i < count && attempts.remaining_; ++i) {
            if (TryFlip(map, geometry, first, adjacent[i], attempts)) {
                return true;
            }
        }
    }
    return false;
}

}

/**
 * @brief Searches for a bounded sequence of diagonal swaps within the same source faces.
 * @param map Candidate topology, restored when clearance fails.
 * @param geometry Complete contact list, updated only after successful validation.
 * @param options Source face locks for this repair.
 * @return Number of accepted flips, or zero if the original representation was retained.
 */
size_t RepairDiagonals(PolygonMap& map, Geometry& geometry, const Options& options) {
    if (geometry.pairs_.empty()) {
        return 0;
    }
    Attempts attempts{options};
    return Search(map, geometry, attempts) ? attempts.accepted_ : 0;
}

}
