/**
 * @file removing.cc
 * @brief Orders the one overflowing roll of a rectangular stock before the edges it consumes.
 * @details Adapted from SolidCraft solidcore-ops blend::overflow_first, WR-634. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "removing.h"

#include "blend.h"
#include "roll.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/axis-box.h"
#include "solid/topo/edge-pick.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {
namespace {

using Point  = glm::dvec3;
using Bounds = std::pair<Point, Point>;

// SolidCore primitive boxes use the default 3D zone. The roll's approximation
// allowance is four times the edge tolerance (fillet_executive/p2.rs).
constexpr double ZONE      = 1.e-5;
constexpr double RAIL_ZONE = ZONE + 4. * ZONE;

/**
 * @brief Returns an inward coordinate vector from a box corner.
 * @param corner Original corner.
 * @param bounds Stock limits.
 * @param index Coordinate perpendicular to the rolling edge.
 * @return Unit displacement into the material.
 */
Point Inward(Point corner, const Bounds& bounds, unsigned index) {
    Point axis{};
    axis[index] = corner[index] == bounds.first[index] ? 1. : -1.;
    return axis;
}

/**
 * @brief Returns the endpoints of a tagged source edge.
 * @param shell Input connectivity.
 * @param edge Physical edge index.
 * @return Two Cartesian corners.
 */
std::array<Point, 2> Ends(const Boundary& shell, std::size_t edge) {
    const auto pair = shell.edges_[edge];
    return {
        shell.vertices_[shell.uses_[pair.x].vertex_], shell.vertices_[shell.uses_[pair.y].vertex_]};
}

/**
 * @brief Identifies the only coordinate varying along a box edge.
 * @param ends Source endpoints.
 * @return Index of the edge direction.
 */
unsigned Along(const std::array<Point, 2>& ends) {
    return ends[0].x != ends[1].x ? 0u : ends[0].y != ends[1].y ? 1u : 2u;
}

/**
 * @brief Clips a rolling section to the far wall and shares each circular side with an end face.
 * @param base Starting corner before rounding.
 * @param run Generator of the strip in its positive direction.
 * @param across Inward direction on the vanishing face.
 * @param up Inward direction on the other support.
 * @param width Width traversed by the roll.
 * @param height Height of the other support.
 * @param radius Rolling radius, at least the width.
 * @param keep Whether to preserve the opposite edge as the second rail.
 * @return A candidate built from three or four longitudinal faces and two end caps.
 */
Body ClipRound(
    Point  base,
    Point  run,
    Point  across,
    Point  up,
    double width,
    double height,
    double radius,
    bool   keep) {
    // The first rail stays tangent to its support. The other rail is the intersection
    // with the far wall. Use the conjugate expression for small overflows.
    const auto delta   = radius - width;
    const auto depth   = std::sqrt((radius - delta) * (radius + delta));
    const auto rise    = keep ? 0. : delta * delta / (radius + depth);
    const auto contact = keep ? depth : radius;
    if (!(contact > 0. && contact <= height && rise >= 0. && rise < contact)) {
        return {};
    }
    const auto first  = base + contact * up;
    const auto radial = -(delta * across + depth * up) / radius;
    auto       band   = Detail::Roll({first, first + run}, {run, run}, -across, radial, radius);
    if (!band) {
        return {};
    }
    const unsigned     n = contact == height ? 3u : 4u;
    std::vector<Point> points;
    points.reserve(2 * n);
    for (unsigned end = 0; end < 2; ++end) {
        const auto corner = base + double(end) * run;
        points.push_back(corner + contact * up);
        points.push_back(corner + width * across + rise * up);
        points.push_back(corner + width * across + height * up);
        if (n == 4) {
            points.push_back(corner + height * up);
        }
    }
    std::vector<TrimmedFace> faces(n + 2);
    std::vector<CurveEdge>   curves;
    curves.reserve(2);
    for (unsigned end = 0; end < 2; ++end) {
        auto arc = band.IsoCurveChecked(1, (*band.Domain().range_[1])[end]);
        if (!arc) {
            return {};
        }
        curves.push_back({
            {end * n, end * n + 1},
            std::move(*arc)
        });
    }
    for (unsigned i = 0; i < n; ++i) {
        const auto j    = (i + 1) % n;
        auto&      face = faces[i];
        face.outer_     = {i, j, j + n, i + n};
        face.surface_ =
            i == 0 ? std::move(band) : Surface::Plane({points[i], points[j] - points[i], run});
        if (!face.surface_) {
            return {};
        }
        faces[n].outer_.push_back(n - 1 - i);
        faces[n + 1].outer_.push_back(i + n);
    }
    faces[n].surface_     = Surface::Plane({base, up, across});
    faces[n + 1].surface_ = Surface::Plane({base + run, across, up});
    return Body::FromPatches(points, faces, curves);
}

/**
 * @brief Classifies a tagged edge by the rectangular support limits and builds the first pass.
 * @param stock Original checked box.
 * @param bounds Tight box limits.
 * @param indices Physical edge indexes in request order.
 * @param picks Original locations for the deletion report.
 * @param radius Common rolling radius.
 * @return The finished box if every remaining pick was removed in full or no overflow occurred.
 */
std::optional<RemovingResult<Body>> Ordered(
    const Body&                  stock,
    const Bounds&                bounds,
    std::span<const std::size_t> indices,
    std::span<const Point>       picks,
    double                       radius) {
    const auto&                shell = stock.Shell();
    const auto                 size  = bounds.second - bounds.first;
    std::optional<std::size_t> lead;
    unsigned                   low = 0, high = 0;
    for (std::size_t i = 0; i < indices.size(); ++i) {
        const auto axis = Along(Ends(shell, indices[i]));
        auto       a = (axis + 1) % 3, b = (axis + 2) % 3;
        if (size[a] > size[b]) {
            std::swap(a, b);
        }
        if (radius < size[a] || (radius == size[a] && indices.size() > 1)) {
            continue;
        }
        if (lead || (indices.size() > 1 && (radius > size[b] || radius - size[a] <= RAIL_ZONE))) {
            return {};
        }
        lead = i;
        low  = a;
        high = b;
    }
    if (!lead) {
        auto result = Fillet(stock, indices, radius);
        if (!result) {
            return {};
        }
        return RemovingResult<Body>{std::move(result), {}};
    }
    // fillet_outline::decide keeps the opposite rim only when the extended
    // ball misses it by more than the stock tolerance. Joint rolls run past.
    const double delta = radius - size[low];
    const bool   keep  = indices.size() == 1 && size[low] < radius - ZONE &&
                      std::sqrt(delta * delta + radius * radius) - radius > ZONE;
    const auto         ends   = Ends(shell, indices[*lead]);
    const auto         across = Inward(ends[0], bounds, low);
    const auto         up     = Inward(ends[0], bounds, high);
    const auto         run    = glm::cross(across, up) * size[Along(ends)];
    const auto         base   = glm::dot(ends[1] - ends[0], run) > 0. ? ends[0] : ends[1];
    std::vector<Point> dropped;
    dropped.reserve(indices.size() - 1);
    for (std::size_t i = 0; i < indices.size(); ++i) {
        if (i == *lead) {
            continue;
        }
        const auto tagged = Ends(shell, indices[i]);
        // Both endpoints must lie on the consumed support and the original segment
        // must span its width. A shortened edge still needs a second pass.
        if (Along(tagged) != low || tagged[0][high] != base[high] ||
            tagged[1][high] != base[high]) {
            return {};
        }
        dropped.push_back(picks[i]);
    }
    auto result = ClipRound(base, run, across, up, size[low], size[high], radius, keep);
    if (!result || !(result.Volume() > 0. && result.Volume() < stock.Volume())) {
        return {};
    }
    return RemovingResult<Body>{std::move(result), std::move(dropped)};
}

}

std::optional<RemovingResult<Body>>
FilletRemoving(const Body& body, std::span<const Point> picks, double radius, FilletTurn turn) {
    if (!body || picks.empty() || picks.size() > 12 || !(radius > 1.e-6 && radius < 1.e6) ||
        WorkScope::Cancelled()) {
        return {};
    }
    if (turn != FilletTurn::MITRE && turn != FilletTurn::MITRE_FIRST && turn != FilletTurn::AUTO) {
        return {};
    }
    const auto bounds = body.Bounds();
    if (!bounds || !Detail::IsAxisBox(body.Shell(), *bounds)) {
        return {};
    }
    const auto                  reach = .05 * glm::length(bounds->second - bounds->first) + 1.e-3;
    std::array<std::size_t, 12> indices{};
    std::array<bool, 12>        used{};
    for (std::size_t i = 0; i < picks.size(); ++i) {
        if (!std::isfinite(glm::length(picks[i])) || WorkScope::Cancelled()) {
            return {};
        }
        const auto hit = NearestEdge(body, picks[i]);
        if (!hit || !(hit->distance_ <= reach) || used[hit->edge_]) {
            return {};
        }
        used[hit->edge_] = true;
        indices[i]       = hit->edge_;
    }
    auto result = Ordered(body, *bounds, std::span(indices).first(picks.size()), picks, radius);
    if (!result || !result->body_.Check(CheckLevel::ALL) || WorkScope::Cancelled()) {
        return {};
    }
    return result;
}

}
