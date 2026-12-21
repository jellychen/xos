/**
 * @file contours.cc
 * @brief Pairs line crossings and reconstructs oriented planar regions.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "contours.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Index = std::uint32_t;
using Ring  = std::vector<Index>;
using Point = glm::dvec3;

/**
 * @brief Empty slot in a bounded shell's incidence table.
 */
constexpr auto kNone = std::numeric_limits<Index>::max();

/**
 * @brief Tests containment using a half-open ray in the local frame.
 * @param points Shared vertex table.
 * @param ring Exterior candidate.
 * @param plane Orthogonal support frame.
 * @param probe One hole corner.
 * @return True for an odd crossing count. Shell construction checks clearance separately.
 */
[[nodiscard]] bool Contains(
    std::span<const Point> points,
    const Ring&            ring,
    const PlaneForm&       plane,
    const Point&           probe) noexcept {
    /*
     * Relative coordinates keep the ray test local even on translated models.
     */
    bool   inside = false;
    Point  a      = points[ring.back()] - probe;
    double y      = glm::dot(a, plane.dv_);
    for (auto id : ring) {
        const Point  b = points[id] - probe;
        const double v = glm::dot(b, plane.dv_);
        if ((y > 0.) != (v > 0.)) {
            const double cross = glm::dot(a, plane.du_) * v - glm::dot(b, plane.du_) * y;
            inside ^= (cross > 0.) == (v > y);
        }
        a = b;
        y = v;
    }
    return inside;
}
}

/**
 * @brief Prepares reusable incidence slots for every original and cut vertex.
 * @param points Borrowed positions stable through the last trace.
 */
Contours::Contours(std::span<const Point> points)
    : points_(points), next_(points.size(), kNone), previous_(points.size(), kNone) {
}

/**
 * @brief Links the open ends of retained fragments before walking the resulting cycles.
 * @param arcs Retained edges with material to their left on the oriented face.
 * @param plane Outward support frame.
 * @param line Direction for sorting interval endpoints, zero to forbid open ends.
 * @param faces Candidate face storage valid only on success.
 * @return False on a branch, ambiguous interval, collapsed ring or orphan hole.
 */
bool Contours::Trace(
    std::span<const glm::uvec2> arcs,
    const PlaneForm&            plane,
    const Point&                line,
    std::vector<PlanarFace>&    faces) {
    /*
     * Enforce one incident fan locally. A branch cannot be fixed by duplicating a corner.
     */
    if (arcs.empty()) {
        return false;
    }
    for (const auto edge : arcs) {
        const auto a = edge.x, b = edge.y;
        if (a == b || next_[a] != kNone || previous_[b] != kNone) {
            return false;
        }
        next_[a]     = b;
        previous_[b] = a;
    }

    /*
     * Starting outside a bounded face, material alternates across open ends.
     * Include every ring in the same sort so a cut through a hole can open it up.
     */
    ends_.clear();
    const Point origin = points_[arcs.front().x];
    for (const auto edge : arcs) {
        const auto a = edge.x, b = edge.y;
        if (previous_[a] == kNone) {
            ends_.emplace_back(glm::dot(points_[a] - origin, line), a);
        }
        if (next_[b] == kNone) {
            ends_.emplace_back(glm::dot(points_[b] - origin, line), b);
        }
    }
    if (!ends_.empty()) {
        if (line == Point{} || ends_.size() % 2) {
            return false;
        }
        std::sort(ends_.begin(), ends_.end());
        for (std::size_t i = 0; i < ends_.size(); i += 2) {
            auto [start, a] = ends_[i];
            auto [end, b]   = ends_[i + 1];
            if (!(start < end) || (i && !(ends_[i - 1].first < start))) {
                return false;
            }
            if (next_[a] != kNone) {
                std::swap(a, b);
            }
            if (next_[a] != kNone || previous_[b] != kNone) {
                return false;
            }
            next_[a]     = b;
            previous_[b] = a;
        }
    }

    /*
     * Consume only touched slots. Signed areas distinguish exteriors and holes,
     * independently of the order in which the input edges were visited.
     */
    const auto          first  = faces.size();
    const auto          normal = glm::cross(plane.du_, plane.dv_);
    std::vector<Ring>   holes;
    std::vector<double> areas;
    for (const auto edge : arcs) {
        Index v = edge.x;
        if (next_[v] == kNone) {
            continue;
        }
        Ring        ring;
        const Point anchor = points_[v];
        double      area   = 0.;
        do {
            ring.push_back(v);
            const auto to = next_[v];
            area += glm::dot(glm::cross(points_[v] - anchor, points_[to] - anchor), normal);
            next_[v] = previous_[v] = kNone;
            v                       = to;
        } while (v != edge.x);
        if (ring.size() < 3 || !std::isfinite(area) || area == 0.) {
            return false;
        }
        if (area > 0.) {
            faces.push_back({std::move(ring), {}, plane});
            areas.push_back(area);
        } else {
            holes.push_back(std::move(ring));
        }
    }

    /*
     * Nested islands are independent faces. Each hole belongs to the innermost
     * surrounding exterior even when another exterior lies inside that hole.
     */
    for (auto& hole : holes) {
        auto owner = areas.size();
        for (std::size_t i = 0; i < areas.size(); ++i) {
            if ((owner == areas.size() || areas[i] < areas[owner]) &&
                Contains(points_, faces[first + i].outer_, plane, points_[hole.front()])) {
                owner = i;
            }
        }
        if (owner == areas.size()) {
            return false;
        }
        faces[first + owner].holes_.push_back(std::move(hole));
    }
    return !areas.empty();
}

}
