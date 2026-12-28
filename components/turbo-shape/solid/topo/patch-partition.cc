/**
 * @file patch-partition.cc
 * @brief Certifies consecutive edge intervals on a single natural surface boundary.
 * @details Uses the same full-span spline correspondence as the four-edge shell builder.
 */

#include "patch-shell.h"

#include "solid/curve/closest.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point = glm::dvec3;

/**
 * @brief Returns the parameter at a topological endpoint without renormalizing the side.
 * @details Test the original edge parameter and the midpoint first. A geometric projection
 * is only a candidate. The caller still checks the entire intervening curve.
 * @param side Complete clamped isoparametric curve.
 * @param vertex Shared vertex to locate.
 * @param hint Increasing or decreasing end of the supplied edge.
 * @param from Native parameter of the preceding vertex.
 * @param stop Native end of the side in traversal order.
 * @param resolution Allowed endpoint rounding error.
 * @return Next strictly ordered parameter including the natural end, or no result.
 */
std::optional<double>
Station(const Curve& side, Point vertex, double hint, double from, double stop, double resolution) {
    const auto accepts = [&](double s) {
        if (!(stop > from ? from < s && s <= stop : stop <= s && s < from)) {
            return false;
        }
        const auto p = side.Point(s);
        return p && glm::distance(*p, vertex) <= resolution;
    };
    if (accepts(stop)) {
        return stop;
    }
    if (accepts(hint)) {
        return hint;
    }
    const double mid = std::midpoint(from, stop);
    if (accepts(mid)) {
        return mid;
    }
    const auto hit = ClosestPoint(side, vertex);
    return hit && accepts(hit->parameter_) ? std::optional(hit->parameter_) : std::nullopt;
}

/**
 * @brief Binds one edge to a restricted side and keeps the native parameter interval.
 * @param shell Checked incidence with an immutable surface on the current face.
 * @param g Private trim tables to update.
 * @param index Directed use in the face loop.
 * @param side Boundary in increasing native order.
 * @param role V-minimum, V-maximum, U-minimum or U-maximum.
 * @param from Starting parameter, updated to the exact shared knot on success.
 * @param stop Final parameter on this side in face order.
 * @param resolution Endpoint accuracy in model units.
 * @return True for a monotone interval certified by the whole spatial control hull.
 */
bool BindInterval(
    Boundary&     shell,
    TrimGeometry& g,
    unsigned      index,
    const Curve&  side,
    unsigned      role,
    double&       from,
    double        stop,
    double        resolution) {
    auto&                use     = shell.uses_[index];
    const auto           pair    = shell.edges_[use.edge_];
    const bool           forward = pair.x == index;
    const auto&          input   = g.curves_[use.edge_];
    std::optional<Curve> line;
    if (!input) {
        line = Curve::LineChecked(
            shell.vertices_[shell.uses_[pair.x].vertex_],
            shell.vertices_[shell.uses_[pair.y].vertex_]);
        if (!line) {
            return false;
        }
    }
    const auto& edge   = input ? *input : *line;
    const auto  vertex = shell.vertices_[shell.uses_[use.next_].vertex_];
    const auto  end =
        Station(side, vertex, edge.Space().Range()[forward ? 1 : 0], from, stop, resolution);
    if (!end) {
        return false;
    }
    const auto [lo, hi] = std::minmax(from, *end);
    const auto interval = side.Segment(lo, hi);
    if (!interval || interval->Space().Range() != glm::dvec2(lo, hi)) {
        return false;
    }
    auto map = MatchBoundary(edge, *interval, forward != (from < stop));
    if (!map) {
        return false;
    }
    const auto  face         = shell.loops_[use.loop_].face_;
    const auto& net          = *g.surfaces_[face].ControlNet();
    use.uv_                  = SideUV(net, role, from);
    g.transverse_[index]     = glm::dvec2(use.uv_[role < 2 ? 1 : 0]);
    g.sides_[index]          = static_cast<unsigned char>(role);
    g.gap_                   = std::max(g.gap_, map.gap_);
    g.tolerances_[use.edge_] = std::max(g.tolerances_[use.edge_], 3. * map.gap_);
    g.maps_[index]           = std::move(map);
    from                     = *end;
    return true;
}

}

bool BindPartition(
    Boundary&                                  shell,
    TrimGeometry&                              g,
    unsigned                                   face,
    const std::array<std::optional<Curve>, 4>& sides,
    double                                     resolution) {
    const auto&                   loop    = shell.loops_[shell.faces_[face].first_];
    const bool                    reverse = g.reversed_[face];
    const std::array<unsigned, 4> order =
        reverse ? std::array{2u, 1u, 3u, 0u} : std::array{0u, 3u, 1u, 2u};
    const auto  first = sides[order.front()] ? order.front() : order[1];
    const auto& start = *sides[first];
    const auto  origin =
        start.Point(start.Space().Range()[(first == 0 || first == 3) == reverse ? 1 : 0]);
    if (!origin) {
        return false;
    }
    unsigned index = loop.first_, hits = 0;
    for (unsigned i = loop.first_; i < loop.first_ + loop.size_; ++i) {
        if (glm::distance(shell.vertices_[shell.uses_[i].vertex_], *origin) <= resolution) {
            index = i;
            ++hits;
        }
    }
    if (hits != 1) {
        return false;
    }
    unsigned remaining = loop.size_;
    for (const auto role : order) {
        if (!sides[role]) {
            continue;
        }
        const auto&  side       = *sides[role];
        const auto   range      = side.Space().Range();
        const bool   increasing = (role == 0 || role == 3) != reverse;
        double       from       = increasing ? range.x : range.y;
        const double stop       = increasing ? range.y : range.x;
        while (from != stop) {
            if (!remaining || WorkScope::Cancelled() ||
                !BindInterval(shell, g, index, side, role, from, stop, resolution)) {
                return false;
            }
            --remaining;
            index = shell.uses_[index].next_;
        }
    }
    return remaining == 0;
}

}
