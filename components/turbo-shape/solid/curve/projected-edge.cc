/**
 * @file projected-edge.cc
 * @brief Reads a retained edge with its own tolerances and shared net allowance.
 * @details C++20 adaptation of SolidCore projection. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "planar-projection.h"

#include "solid/topo/body.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Images = std::vector<SketchProjection>;
using Point  = glm::dvec3;

/**
 * @brief Proposes a circle plane from seventeen samples before whole-curve certification.
 * @param curve Spatial edge.
 * @param range Native interval.
 * @return Local source frame or no value if any sample misses the candidate circle.
 */
std::optional<PlaneForm> CircleFrame(const Curve& curve, glm::dvec2 range) noexcept {
    std::array<Point, 17> samples;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const auto p = curve.Point(range.x + (range.y - range.x) * double(i) / 16.);
        if (!p) {
            return {};
        }
        samples[i] = *p;
    }
    const auto   a      = samples.front();
    const bool   closed = glm::distance(a, samples.back()) <= 1.e-9 * std::max(glm::length(a), 1.);
    const auto   u = samples[closed ? 5 : 8] - a, v = samples[closed ? 11 : 16] - a;
    const auto   normal = glm::cross(u, v);
    const double square = glm::dot(normal, normal);
    if (!(square >= 1.e-24 && std::sqrt(square) > 1.e-9)) {
        return {};
    }
    const auto center =
        a + (glm::cross(normal, u) * glm::dot(v, v) + glm::cross(v, normal) * glm::dot(u, u)) /
                (2. * square);
    const double radius = glm::distance(center, a);
    if (!(radius > 1.e-9 && std::isfinite(radius))) {
        return {};
    }
    const auto   n   = normal / std::sqrt(square);
    const double tol = 1.e-7 * std::max(1., radius);
    for (auto p : samples) {
        if (!(std::abs(glm::distance(p, center) - radius) < tol &&
              std::abs(glm::dot(p - center, n)) < tol)) {
            return {};
        }
    }
    const auto x = (a - center) / radius;
    return PlaneForm{center, x, glm::cross(n, x)};
}

/**
 * @brief Preserves a straight edge, including a projection along its direction.
 * @param ends Source vertices.
 * @param plane Local sketch frame.
 * @param tolerance Requested absolute precision.
 * @param limit Control count bound.
 * @param maxCoord Coordinate bound.
 * @return Native line image or classified linear spline.
 */
std::optional<Images> StraightEdge(
    const SpatialLine& ends,
    const PlaneForm&   plane,
    double             tolerance,
    std::size_t        limit,
    double             maxCoord) {
    const auto local = [&](Point p) {
        return glm::dvec2(
            glm::dot(p - plane.origin_, plane.du_), glm::dot(p - plane.origin_, plane.dv_));
    };
    const auto   a = ends.front(), delta = ends.back() - a;
    const double distance = glm::length(delta);
    if (!(distance > 0. && std::isfinite(distance))) {
        return Images{};
    }
    const auto       b = a + distance * (delta / distance);
    const auto       x = local(a), y = local(b);
    constexpr double eps    = std::numeric_limits<double>::epsilon() * 256.;
    const double     origin = glm::length(plane.origin_);
    const double     error  = (glm::length(a) + glm::length(b) + origin) * eps;
    const auto       n      = glm::cross(plane.du_, plane.dv_);
    if (error < tolerance * .1 && glm::distance(x, y) > tolerance &&
        std::abs(glm::dot(a - plane.origin_, n) - glm::dot(b - plane.origin_, n)) + error <=
            tolerance) {
        const PlanarPiece piece = PlanarLine{x, y};
        return ClassifyPieces(plane, std::span(&piece, 1), limit, maxCoord);
    }
    for (auto p : {a, b}) {
        if ((std::abs(p.x) + std::abs(p.y) + std::abs(p.z) + origin) * eps > tolerance * .1) {
            return Images{};
        }
    }
    const PlanarPiece piece = ProjectedSpline{
        {x, y},
        {0., 0., 1., 1.},
        {},
        1, false
    };
    return ClassifyPieces(plane, std::span(&piece, 1), limit, maxCoord);
}

}

/**
 * @brief Projects one retained edge without changing the source body.
 * @param body Immutable boundary snapshot.
 * @param plane Target orthonormal frame.
 * @param index Edge index in the snapshot.
 * @param tolerance Absolute tolerance in model units.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @return Images, empty for missing or unresolved edges or no value on refusal.
 */
std::optional<std::vector<SketchProjection>> ProjectedEdge(
    const Body&      body,
    const PlaneForm& plane,
    std::size_t      index,
    double           tolerance,
    std::size_t      limit,
    double           maxCoord) {
    std::size_t nets = 0;
    return ProjectedEdgeWithin(body, plane, index, tolerance, limit, maxCoord, nets);
}

/**
 * @brief Projects one retained edge without changing the source body.
 * @param body Immutable boundary snapshot.
 * @param plane Target orthonormal frame.
 * @param index Edge index in the snapshot.
 * @param tolerance Absolute tolerance in model units.
 * @param limit Maximum controls per output spline.
 * @param maxCoord Exclusive sketch coordinate limit.
 * @param nets Shared control visits remaining after debiting the operation.
 * @return Images, empty for missing or unresolved edges or no value on refusal.
 */
std::optional<std::vector<SketchProjection>> ProjectedEdgeWithin(
    const Body&      body,
    const PlaneForm& plane,
    std::size_t      index,
    double           tolerance,
    std::size_t      limit,
    double           maxCoord,
    std::size_t&     nets) {
    const auto ids = body.EdgeVertices(index);
    if (!ids || !(std::isfinite(tolerance) && tolerance > 0.)) {
        return Images{};
    }
    const auto& shell = body.Shell();
    SpatialLine ends{shell.vertices_[ids->x], shell.vertices_[ids->y]};
    if (!shell.geometry_ || !shell.geometry_->curves_[index]) {
        return StraightEdge(ends, plane, tolerance, limit, maxCoord);
    }

    const auto& curve = *shell.geometry_->curves_[index];
    const bool  big   = IsBigNet(curve);
    if (big && (curve.Space().Degree() > 9 || curve.Controls().size() > 9500)) {
        return {};
    }
    const auto   range  = curve.Space().Range();
    const double source = body.EdgeTolerance(index).value_or(0.);
    for (unsigned i = 0; i < 2; ++i) {
        const auto p = curve.Point(range[i]);
        if (!p) {
            return Images{};
        }
        const double gap = glm::distance(*p, ends[i]);
        if (gap > tolerance) {
            if (gap > source) {
                return Images{};
            }
            ends[i] = *p;
        }
    }

    std::size_t work   = 262144;
    auto        pieces = ProjectCurveWithin(curve, range, true, ends, plane, tolerance, work, nets);
    if (!pieces) {
        return Images{};
    }
    if (std::ranges::any_of(*pieces, [](const auto& piece) {
            return std::holds_alternative<ProjectedSpline>(piece);
        })) {
        if (auto frame = CircleFrame(curve, range)) {
            work             = 262144;
            const auto proof = ProjectCurve(curve, range, true, ends, *frame, tolerance, work);
            if (proof && proof->size() == 1) {
                if (auto* arc = std::get_if<CircularArc>(&proof->front())) {
                    return ProjectArcs(*frame, plane, std::span(arc, 1), maxCoord);
                }
            }
        }
    }
    return big ? ClassifyPiecesWithin(plane, *pieces, limit, maxCoord, nets)
               : ClassifyPieces(plane, *pieces, limit, maxCoord);
}

}
