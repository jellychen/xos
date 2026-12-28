/**
 * @file validation.cc
 * @brief Verifies vertex fans and uses oriented projections to exclude self-intersections.
 */

#include "validation.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <utility>

namespace XOS::Font::Detail {
namespace {

/**
 * @brief Test whether two points lie strictly on one side of a line.
 * @param a First line point.
 * @param b Second line point.
 * @param c First query point.
 * @param d Second query point.
 * @return True when the line separates its segment from both query points.
 */
bool SameSide(Point a, Point b, Point c, Point d) noexcept {
    /*
     * Treat collinear contact conservatively, including a vertex on another rim.
     */
    const double first  = Cross(b - a, c - a);
    const double second = Cross(b - a, d - a);
    return (first > 0 && second > 0) || (first < 0 && second < 0);
}

/**
 * @brief Sweep the silhouette in X to reject crossings and nonadjacent contacts.
 * @param profile Unique boundary points and their directed successors.
 * @return True for separate simple cycles.
 * @throws std::bad_alloc If sweep storage cannot grow.
 * @throws std::length_error If the sweep exceeds container capacity.
 */
bool IsSimple(const Profile& profile) {
    /*
     * Each entry sorts an edge by its leftmost endpoint. Edges in distant glyphs
     * leave the search interval before any orientation tests are needed.
     */
    const auto&                              points = profile.points_;
    const auto&                              next   = profile.next_;
    std::vector<std::pair<double, unsigned>> order;
    order.reserve(points.size());
    for (unsigned i = 0; i < points.size(); ++i) {
        order.emplace_back(std::min(points[i].x_, points[next[i]].x_), i);
    }
    std::sort(order.begin(), order.end());
    for (std::size_t k = 0; k < order.size(); ++k) {
        /*
         * Adjacent noncollinear edges have exactly their shared endpoint in common.
         */
        const unsigned i     = order[k].second;
        const Point    a     = points[i];
        const Point    b     = points[next[i]];
        const double   right = std::max(a.x_, b.x_);
        for (std::size_t l = k + 1; l < order.size() && order[l].first <= right; ++l) {
            /*
             * Reject disjoint vertical ranges before computing the four orientations.
             */
            const unsigned j = order[l].second;
            const Point    c = points[j];
            const Point    d = points[next[j]];
            if (next[i] == j || next[j] == i || std::max(a.y_, b.y_) < std::min(c.y_, d.y_) ||
                std::max(c.y_, d.y_) < std::min(a.y_, b.y_)) {
                continue;
            }
            if (!SameSide(a, b, c, d) && !SameSide(c, d, a, b)) {
                return false;
            }
        }
    }
    return true;
}

}

/**
 * @brief Prove each cap vertex has one open fan from successor to predecessor.
 * @param profile Triangulation containing only unique rim vertices.
 * @return True when all incident triangles are consumed once in boundary order.
 * @throws std::bad_alloc If adjacency or sweep storage cannot grow.
 * @throws std::length_error If the domain exceeds container capacity.
 */
bool IsValidProfile(const Profile& profile) {
    if (profile.triangles_.empty() || !IsSimple(profile)) {
        return false;
    }

    /*
     * Group opposite directed edges by vertex using prefix sums. This avoids a
     * hash lookup per half-edge and needs no allocations per vertex.
     */
    const auto               count = profile.points_.size();
    std::vector<std::size_t> offsets(count + 1);
    for (const auto& face : profile.triangles_) {
        for (const auto vertex : face) {
            ++offsets[vertex];
        }
    }
    std::partial_sum(offsets.begin(), offsets.end(), offsets.begin());
    std::vector<std::pair<unsigned, unsigned>> arcs(offsets.back());
    for (const auto& face : profile.triangles_) {
        for (unsigned i = 0; i < 3; ++i) {
            arcs[--offsets[face[i]]] = {face[(i + 1) % 3], face[(i + 2) % 3]};
        }
    }

    /*
     * A link arc maps one neighbor to the next around the center. Walking exactly
     * the degree rejects gaps, repeated directions and disconnected secondary fans.
     */
    constexpr auto        kMissing = std::numeric_limits<unsigned>::max();
    std::vector<unsigned> link(count, kMissing);
    for (unsigned i = 0; i < count; ++i) {
        for (auto j = offsets[i]; j < offsets[i + 1]; ++j) {
            /*
             * Two arcs with the same start would use one oriented edge twice.
             */
            const auto [a, b] = arcs[j];
            if (link[a] != kMissing) {
                return false;
            }
            link[a] = b;
        }

        /*
         * Clear visited entries in place to reuse the scratch table for the next fan.
         */
        unsigned neighbor = profile.next_[i];
        for (auto j = offsets[i]; j < offsets[i + 1]; ++j) {
            if (link[neighbor] == kMissing) {
                return false;
            }
            neighbor = std::exchange(link[neighbor], kMissing);
        }
        if (profile.next_[neighbor] != i) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Test final coordinates using the known topology of the swept surface.
 * @param mesh Caps and strips with shared indices in increasing Z order.
 * @param wall Nonnegative distance from the middle plane to either straight wall seam.
 * @return False for a fold, zero area, nonfinite normal or inverted projected triangle.
 */
bool IsValidSolid(const Mesh& mesh, double wall) noexcept {
    /*
     * Each verified cap fan is closed by one strip. Each intermediate vertex joins
     * two strips on the same cycle. There are no other vertices or stitched seams.
     * On either side of the wall the projected boundary has winding one in material,
     * zero outside. Strictly oriented projected faces therefore cover each interior
     * point once. This checks the actual diagonals without a 3D all-pairs search.
     */
    for (const auto& face : mesh.triangles_) {
        /*
         * Check all normal components directly to avoid squaring small areas.
         */
        const auto& [ax, ay, az] = mesh.positions_[face[0]];
        const auto& [bx, by, bz] = mesh.positions_[face[1]];
        const auto& [cx, cy, cz] = mesh.positions_[face[2]];
        const double nx          = (by - ay) * (cz - az) - (bz - az) * (cy - ay);
        const double ny          = (bz - az) * (cx - ax) - (bx - ax) * (cz - az);
        const double nz          = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
        if (!std::isfinite(nx) || !std::isfinite(ny) || !std::isfinite(nz) ||
            (nx == 0 && ny == 0 && nz == 0)) {
            return false;
        }

        /*
         * Only the vertical extrusion of the checked simple boundary projects to
         * lines. All other triangles must have the sign of their respective cap.
         */
        if (std::min({az, bz, cz}) >= wall) {
            if (!(nz > 0)) {
                return false;
            }
        } else if (std::max({az, bz, cz}) <= -wall) {
            if (!(nz < 0)) {
                return false;
            }
        } else if (!((ax == bx && ay == by) || (bx == cx && by == cy) || (cx == ax && cy == ay))) {
            return false;
        }
    }
    return true;
}

}
