/**
 * @file section-points.cc
 * @brief Resolves oriented face intersections on the original straight edges.
 * @details Adapted from NVIDIA SMLib SmPlane, SmExtent2d and SmLine. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "plane-cut.h"

#include "solid/curve/plane-section.h"
#include "solid/curve/segment-intersection.h"
#include "solid/nurbs/solve-three.h"
#include "solid/query/box-trim.h"
#include "solid/query/face-index.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point            = glm::dvec3;
using UV               = glm::dvec2;
constexpr double kZero = 1.e-12;

/**
 * @brief Finds the two parameters at which an infinite line meets a UV rectangle.
 * @param a Initial line point in UV.
 * @param b Second line point in UV.
 * @param low Lower domain corner.
 * @param high Upper domain corner.
 * @param tolerance Distance allowed beyond the other coordinate's bounds.
 * @return Intersection with the input segment, absent for parallel or empty cuts.
 */
std::optional<UV> ClipRange(UV a, UV b, UV low, UV high, double tolerance) noexcept {
    const auto delta = b - a;
    double     first = std::numeric_limits<double>::infinity(), last = -first;
    for (int axis = 0; axis < 2; ++axis) {
        if (std::abs(delta[axis]) <= kZero) {
            continue;
        }
        const int other = 1 - axis;
        for (const auto bound : {low[axis], high[axis]}) {
            const auto t = (bound - a[axis]) / delta[axis];
            const auto y = a[other] + t * delta[other];
            if (y >= low[other] - tolerance && y <= high[other] + tolerance) {
                first = std::min(first, t);
                last  = std::max(last, t);
            }
        }
    }
    if (std::abs(1. - first) < kZero || std::abs(last) < kZero) {
        return {};
    }
    first = std::max(0., first);
    last  = std::min(1., last);
    return first < last ? std::optional(UV(first, last)) : std::nullopt;
}

/**
 * @brief Solves the two planes and the perpendicular plane through the bounded midpoint.
 * @param chart Bounded planar face.
 * @param low Lower UV bound.
 * @param high Upper UV bound.
 * @param origin A point on the unbounded cutting support.
 * @param normal Unit cutting normal for this half.
 * @return Directed section with the same origin and evaluation scale as SmLine.
 */
std::optional<SpatialLine>
SectionLine(const PlanarChart& chart, UV low, UV high, Point origin, Point normal) noexcept {
    const auto& plane = chart.frame_;
    auto        face  = glm::cross(plane.du_, plane.dv_);
    face /= glm::length(face);
    auto         direction = glm::cross(face, normal);
    const double square    = glm::dot(direction, direction);
    if (!(square >= 1.e-16)) {
        return {};
    }
    direction /= std::sqrt(square);
    const auto uv       = (low + .5 * (high - low)) * chart.scale_;
    const auto center   = plane.origin_ + uv.x * plane.du_ + uv.y * plane.dv_;
    bool       adjusted = false;
    const auto base     = SolveThree(
        {face, normal, direction},
        {glm::dot(face, center), glm::dot(normal, origin), glm::dot(direction, center)},
        &adjusted);
    if (!base || adjusted) {
        return {};
    }

    /*
     * SmExtent3d uses min + t * (max - min) even at the midpoint.
     * Retain this order and the two weighted sums in TrimPlaneLineToPlaneDomain.
     */
    const auto   middle = chart.low_ + .5 * (chart.high_ - chart.low_);
    const double reach  = 2. * glm::distance(chart.high_, middle);
    const auto   a = *base - reach * direction, b = *base + reach * direction;
    const auto   project = [&](Point p) {
        const auto r = p - plane.origin_;
        return UV(glm::dot(plane.du_, r), glm::dot(plane.dv_, r)) / chart.scale_;
    };
    const auto span = ClipRange(
        project(a),
        project(b),
        low,
        high,
        ZoneTolerance() / std::max(chart.scale_.x, chart.scale_.y));
    if (!span) {
        return {};
    }
    const auto   start  = (1. - span->x) * a + span->x * b;
    const auto   end    = (1. - span->y) * a + span->y * b;
    const double length = glm::distance(start, end);
    if (!(length >= ZoneTolerance())) {
        return {};
    }
    return SpatialLine{start, start + length * direction};
}

/**
 * @brief Reprojects the line-line hit and evaluates the original edge parameter range.
 * @param section Directed section of the face.
 * @param edge Source curve in increasing parameter order.
 * @param nominal Shared crossing used during topology construction.
 * @return Point on the original edge, absent for an ambiguous or inconsistent match.
 */
std::optional<Point>
OnEdge(const SpatialLine& section, const SpatialLine& edge, Point nominal) noexcept {
    const auto hits = IntersectSegments(section, edge, ZoneTolerance());
    if (!hits || hits->count_ != 1) {
        return {};
    }
    const auto   delta  = edge[1] - edge[0];
    const double square = glm::dot(delta, delta);
    if (!(square >= kZero * kZero)) {
        return {};
    }
    const double u = glm::dot(hits->points_[0] - edge[0], delta) / square;
    if (!(u > 0. && u < 1.)) {
        return {};
    }
    const double length    = std::sqrt(square);
    const double parameter = u * length;
    const auto   point     = edge[0] + (parameter / length * length) * (delta / length);
    if (point == edge[0] || point == edge[1] ||
        !(glm::distance(point, nominal) <= ZoneTolerance())) {
        return {};
    }
    return point;
}

/**
 * @brief Obtains the two orientations of a face section, sharing the support data.
 * @param body Original shell.
 * @param id Face in the source shell.
 * @param boxSize Dimensions for a canonical box or absent for general planar charts.
 * @param cut Plane and its unit normal.
 * @return Negative and positive section lines in slice order.
 */
std::array<std::optional<SpatialLine>, 2> FaceSections(
    const Body&                 body,
    std::size_t                 id,
    const std::optional<Point>& boxSize,
    const PlaneCut&             cut) noexcept {
    const auto& shell   = body.Shell();
    const auto& support = shell.faces_[id].plane_;
    const auto  frame   = CutFrame(support);
    if (!frame) {
        return {};
    }
    PlanarChart chart;
    chart.frame_ = *frame;
    FaceBox box;
    UV      low(std::numeric_limits<double>::max()), high = -low;
    for (const auto& use : body.FaceEdges(id)) {
        const auto p = shell.vertices_[use.vertex_];
        box.low_     = glm::min(box.low_, p);
        box.high_    = glm::max(box.high_, p);
        if (!boxSize) {
            const auto r = p - frame->origin_;
            const UV   uv(glm::dot(frame->du_, r), glm::dot(frame->dv_, r));
            low  = glm::min(low, uv);
            high = glm::max(high, uv);
        }
    }
    if (boxSize) {
        low = UV(0.);
        if (!BoxTrim::Chart(*boxSize, box, glm::cross(frame->du_, frame->dv_), chart, high)) {
            return {};
        }
    } else {
        chart.low_  = box.low_ - ZoneTolerance();
        chart.high_ = box.high_ + ZoneTolerance();
    }
    return {
        SectionLine(chart, low, high, cut.frame_.origin_, -cut.normal_),
        SectionLine(chart, low, high, cut.frame_.origin_, cut.normal_)};
}

}

/**
 * @brief Refines strict crossings in face order after the common cap loops have closed.
 * @param body Original operand.
 * @return Positive-side positions indexed relative to the first crossing. Negative-side
 * positions replace the corresponding points in the shared table.
 */
std::vector<glm::dvec3> PlaneCut::SectionPoints(const Body& body) {
    const auto& shell = body.Shell();
    const auto  base  = shell.vertices_.size();
    if (points_.size() == base) {
        return {};
    }
    std::vector<Point> front(
        points_.size() - base, Point(std::numeric_limits<double>::quiet_NaN()));
    const auto boxSize = BoxTrim::Dimensions(body);
    /*
     * SmPrimitiveCreation visits the XY pair, then YZ and XZ. Each edge takes
     * its first point classification, including on the two reversed supports.
     */
    constexpr std::array<std::size_t, 6> kBoxOrder{0, 1, 5, 3, 2, 4};
    std::size_t                          pending = front.size();
    for (std::size_t i = 0; i < shell.faces_.size() && pending; ++i) {
        const auto id         = boxSize ? kBoxOrder[i] : i;
        const auto uses       = body.FaceEdges(id);
        const auto needsPoint = [&](const EdgeUse& use) {
            const auto index = crossing_[use.edge_];
            return index != std::numeric_limits<std::uint32_t>::max() &&
                   std::isnan(front[index - base].x);
        };
        if (!std::ranges::any_of(uses, needsPoint)) {
            continue;
        }
        const auto lines = FaceSections(body, id, boxSize, *this);
        if (!lines[0] || !lines[1]) {
            continue;
        }
        for (const auto& use : uses) {
            if (!needsPoint(use)) {
                continue;
            }
            const auto  index = crossing_[use.edge_];
            SpatialLine edge{
                shell.vertices_[use.vertex_], shell.vertices_[shell.uses_[use.next_].vertex_]};
            if (boxSize) {
                const auto start = glm::min(edge[0], edge[1]);
                edge             = {start, glm::max(edge[0], edge[1])};
            }
            const auto backPoint  = OnEdge(*lines[0], edge, points_[index]);
            const auto frontPoint = OnEdge(*lines[1], edge, points_[index]);
            if (backPoint && frontPoint) {
                points_[index]      = *backPoint;
                front[index - base] = *frontPoint;
                --pending;
            }
        }
    }
    /*
     * A near-parallel or touching line can have no isolated segment hit.
     * Keep the strict signed-distance crossing for both adjacent faces there.
     */
    if (pending) {
        for (std::size_t i = 0; i < front.size(); ++i) {
            if (std::isnan(front[i].x)) {
                front[i] = points_[base + i];
            }
        }
    }
    return front;
}

}
