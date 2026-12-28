/**
 * @file corner-cut.cc
 * @brief Resolves vertex setbacks and builds the four oriented tool half-spaces.
 * @details Adapted from SolidCore vertex_chamfer. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "vertex-chamfer.h"
#include "corner-tools.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <compare>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {
using Point               = glm::dvec3;
using Index               = std::uint32_t;
constexpr double kAxisTie = 1.e-9;

/**
 * @brief Resolves a near tie using rounded absolute, then signed, components.
 * @param a First candidate's unit direction.
 * @param b Second candidate's unit direction.
 * @param farA First endpoint.
 * @param farB Second endpoint.
 * @return True when the first candidate has the larger SolidCore key.
 */
[[nodiscard]] bool Prefer(Point a, Point b, Point farA, Point farB) noexcept {
    for (const bool absolute : {true, false}) {
        for (int j = 0; j < 3; ++j) {
            const auto x = std::llround((absolute ? std::abs(a[j]) : a[j]) / kAxisTie);
            const auto y = std::llround((absolute ? std::abs(b[j]) : b[j]) / kAxisTie);
            if (x != y) {
                return x > y;
            }
        }
    }
    for (int j = 0; j < 3; ++j) {
        const auto order = std::strong_order(farA[j], farB[j]);
        if (order != 0) {
            return order > 0;
        }
    }
    return false;
}

/**
 * @brief Forms a unit normal with the plan evaluator's minimum vector length.
 * @param v Vector to normalize in place.
 * @return True for a finite direction.
 */
[[nodiscard]] bool Unit(Point& v) noexcept {
    const auto length = glm::length(v);
    if (!(length > 1.e-9 && std::isfinite(length))) {
        return false;
    }
    v /= length;
    return true;
}

/**
 * @brief Builds the cutting plane and enclosing tool from the actual contact positions.
 * @param at Vertex to remove.
 * @param distances Requested positive setbacks.
 * @param cut Ordered contacts on entry, completed local plan on success.
 * @return False on a flat corner or a numerically singular tool.
 */
[[nodiscard]] bool Cutter(Point at, Point distances, CornerCut& cut) noexcept {
    const auto& [a, b, c] = cut.points_;
    const double det      = glm::dot(a - at, glm::cross(b - at, c - at));
    const auto   span     = glm::cross(b - a, c - a);
    auto         normal   = span;
    if (!(std::abs(det) > 1.e-9 * distances.x * distances.y * distances.z && std::isfinite(det)) ||
        !Unit(normal)) {
        return false;
    }
    /*
     * Keep signed zero when reversing normals. The vector unary minus in
     * GLM 1.0.3 computes zero minus the vector and loses that sign.
     */
    if (glm::dot(normal, at - a) < 0.) {
        normal = {-normal.x, -normal.y, -normal.z};
    }
    cut.plane_                = {normal, glm::dot(normal, a)};
    cut.tool_[0]              = {-normal.x, -normal.y, -normal.z, -cut.plane_.w};
    cut.volume_               = std::abs(det) / 6.;
    cut.area_                 = glm::length(span) / 2.;
    const auto           mid  = (a + b + c) * (1. / 3.);
    const auto           apex = at + (at - mid) * .5;
    std::array<Point, 3> base;
    for (unsigned i = 0; i < 3; ++i) {
        base[i] = mid + (cut.points_[i] - mid) * 2.;
    }
    for (unsigned i = 0; i < 3; ++i) {
        auto n = glm::cross(base[i] - apex, base[(i + 1) % 3] - apex);
        if (!Unit(n)) {
            return false;
        }
        if (glm::dot(n, base[(i + 2) % 3] - apex) > 0.) {
            n = {-n.x, -n.y, -n.z};
        }
        cut.tool_[i + 1] = {n, glm::dot(n, apex)};
    }
    return true;
}

/**
 * @brief Orders the three incident straight edges and reserves the requested lengths.
 * @param body Immutable input.
 * @param distances X, then Y, then remaining setback.
 * @param used Distance already reserved at the other end of each edge.
 * @param cut Picked vertex and its three incident edge indices.
 * @return True for a valid nonoverlapping local tetrahedron.
 */
[[nodiscard]] bool
Contacts(const Body& body, Point distances, std::span<double> used, CornerCut& cut) {
    const auto&          shell = body.Shell();
    const auto           at    = shell.vertices_[cut.vertex_];
    std::array<Point, 3> ends, units;
    for (int i = 0; i < 3; ++i) {
        const auto edge = cut.edges_[i];
        const auto pair = body.EdgeVertices(edge).value();
        if (pair.x == pair.y || (shell.geometry_ && edge < shell.geometry_->curves_.size() &&
                                 shell.geometry_->curves_[edge])) {
            return false;
        }
        ends[i]  = shell.vertices_[pair.x == cut.vertex_ ? pair.y : pair.x];
        units[i] = ends[i] - at;
        if (!Unit(units[i])) {
            return false;
        }
    }
    for (int i = 0; i < 3; ++i) {
        double most = 0.;
        for (int j = i; j < 3; ++j) {
            most = std::max(most, std::abs(units[j][i]));
        }
        int best = -1;
        for (int j = i; j < 3; ++j) {
            if (std::abs(units[j][i]) >= most - kAxisTie &&
                (best < 0 || Prefer(units[j], units[best], ends[j], ends[best]))) {
                best = j;
            }
        }
        std::swap(cut.edges_[best], cut.edges_[i]);
        std::swap(ends[best], ends[i]);
        std::swap(units[best], units[i]);
        const auto   far    = ends[i];
        const double length = glm::length(far - at), d = distances[i];
        auto&        taken = used[cut.edges_[i]];
        if (d + taken > length + Detail::CornerLengthSlack(at, far, length)) {
            return false;
        }
        taken          = d;
        cut.points_[i] = d >= length ? far : at + (far - at) * (d / length);
    }
    return Cutter(at, distances, cut);
}
}

/**
 * @brief Resolves picks and orders the three straight edges of each selected corner.
 * @param body Immutable source solid.
 * @param vertices Model points near distinct vertices, in feature order.
 * @param distances Setbacks on the edge most aligned with X, then Y, then the remaining edge.
 * @return Local geometric plans before convexity and interference checks, or no value on failure.
 */
std::optional<std::vector<CornerCut>>
PlanVertexChamfers(const Body& body, std::span<const Point> vertices, Point distances) {
    if (!body || vertices.empty() || WorkScope::Cancelled()) {
        return {};
    }
    for (int i = 0; i < 3; ++i) {
        if (!(distances[i] > 0. && std::isfinite(distances[i]))) {
            return {};
        }
    }
    const auto& shell  = body.Shell();
    const auto& points = shell.vertices_;
    if (vertices.size() > points.size()) {
        return {};
    }
    auto low = points.front(), high = low;
    for (const auto& p : points) {
        low  = glm::min(low, p);
        high = glm::max(high, p);
    }
    const double           reach = std::max(1.e-6, 1.e-3 * glm::length(high - low));
    std::vector<CornerCut> cuts(vertices.size());
    std::vector<Index>     owners(points.size(), VertexChamferHistory::kGenerated);
    for (Index i = 0; i < vertices.size(); ++i) {
        if (WorkScope::Cancelled()) {
            return {};
        }
        Index  id   = 0;
        double best = std::numeric_limits<double>::infinity();
        for (Index v = 0; v < points.size(); ++v) {
            const auto   delta  = points[v] - vertices[i];
            const double square = glm::dot(delta, delta);
            if (square < best) {
                best = square;
                id   = v;
            }
        }
        if (!(std::sqrt(best) <= reach) || owners[id] != VertexChamferHistory::kGenerated) {
            return {};
        }
        cuts[i].vertex_ = id;
        owners[id]      = i;
    }

    /*
     * One directed use starts at the selected vertex for each incident edge.
     * Gather all fans once, keeping the requested pick order.
     */
    std::vector<unsigned char> degree(cuts.size());
    for (const auto& use : shell.uses_) {
        const auto i = owners[use.vertex_];
        if (i != VertexChamferHistory::kGenerated) {
            if (degree[i] >= 3) {
                return {};
            }
            cuts[i].edges_[degree[i]++] = use.edge_;
        }
    }
    std::vector<double> used(shell.edges_.size());
    for (std::size_t i = 0; i < cuts.size(); ++i) {
        if (degree[i] != 3 || !Contacts(body, distances, used, cuts[i]) || WorkScope::Cancelled()) {
            return {};
        }
    }
    return cuts;
}

}
