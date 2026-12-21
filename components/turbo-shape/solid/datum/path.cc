/**
 * @file path.cc
 * @brief Constructs spatial arcs and locates datums on native curves and shared edges.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "path.h"

#include "points.h"

#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Borrows an explicit curve after bounds checks.
 * @param shell Shell holding the edge.
 * @param edge Shared edge index.
 * @return Curve pointer or null for straight or missing edges.
 */
const Curve* NativeEdge(const Boundary& shell, std::size_t edge) noexcept {
    if (edge >= shell.edges_.size() || !shell.geometry_ ||
        edge >= shell.geometry_->curves_.size()) {
        return nullptr;
    }
    const auto& curve = shell.geometry_->curves_[edge];
    return curve ? &*curve : nullptr;
}
}

/**
 * @brief Builds an oriented rational arc on the unit knot interval.
 * @param center Circle center.
 * @param normal Nonzero rotation axis.
 * @param radius Positive circle radius.
 * @param start Start point defining an in-plane radial direction.
 * @param sweep Positive radians up to one revolution.
 * @return Quadratic spline or no value for invalid geometry.
 */
std::optional<Curve>
ArcCurve(glm::dvec3 center, glm::dvec3 normal, double radius, glm::dvec3 start, double sweep) {
    const auto direction = UnitDirection(start - center);
    if (!direction || !(radius > 0. && sweep > 0.)) {
        return {};
    }
    return Curve::Arc(center, *direction * radius, normal, sweep);
}

/**
 * @brief Constructs the oriented arc passing through three distinct points in order.
 * @param start First point.
 * @param via Intermediate point.
 * @param end Last point.
 * @return Rational arc or no value for a singular configuration.
 */
std::optional<Curve> ArcThrough(glm::dvec3 start, glm::dvec3 via, glm::dvec3 end) {
    const auto   a = via - start, b = end - start;
    const double scale = std::max(glm::length(a), glm::length(b));
    if (!(scale > 0. && std::isfinite(scale))) {
        return {};
    }
    const auto u = a / scale, v = b / scale, w = glm::cross(u, v);
    const auto square = glm::dot(w, w);
    if (!(square > 1.e-26)) {
        return {};
    }

    const auto centerOffset =
        scale * (glm::dot(u, u) * glm::cross(v, w) + glm::dot(v, v) * glm::cross(w, u)) /
        (2. * square);
    const auto normal = w / std::sqrt(square);
    const auto last   = b - centerOffset;
    double     sweep  = std::atan2(
        glm::dot(normal, glm::cross(-centerOffset, last)), glm::dot(-centerOffset, last));
    if (sweep < 0.) {
        sweep += 2. * std::numbers::pi;
    }
    /*
     * The reference conic construction keeps an extra degree of slack
     * before adding another span at each quadrant boundary.
     */
    const auto     degrees = sweep * (180. / std::numbers::pi);
    const unsigned spans   = 1u + (degrees >= 91.) + (degrees >= 181.) + (degrees >= 271.);
    return Curve::Arc(start + centerOffset, -centerOffset, normal, sweep, spans);
}

/**
 * @brief Recognizes circular quadratic pieces by their homogeneous controls.
 * @param curve Borrowed spatial spline.
 * @return Oriented circle or no value when the control polygon fails certification.
 */
std::optional<DatumCircle> CurveCircle(const Curve& curve) noexcept {
    PlaneForm  frame;
    const auto radius = Detail::CircularFrame(curve, frame);
    const auto axis   = UnitDirection(glm::cross(frame.du_, frame.dv_));
    if (!(radius > 0. && std::isfinite(radius)) || !axis) {
        return {};
    }
    return DatumCircle{frame.origin_, *axis, radius};
}

/**
 * @brief Finds the circle of a shared edge.
 * @param shell Borrowed boundary.
 * @param edge Shared edge index.
 * @return Oriented circle or no value for a missing or noncircular edge.
 */
std::optional<DatumCircle> EdgeCircle(const Boundary& shell, std::size_t edge) noexcept {
    if (const auto* curve = NativeEdge(shell, edge)) {
        return CurveCircle(*curve);
    }
    return {};
}

/**
 * @brief Checks a straight edge against every positive-weight control.
 * @param shell Borrowed boundary.
 * @param edge Shared edge index.
 * @return Oriented supporting line or no value for invalid or curved geometry.
 */
std::optional<DatumLine> EdgeLine(const Boundary& shell, std::size_t edge) noexcept {
    const auto a = shell.EdgePoint(edge, 0.), b = shell.EdgePoint(edge, 1.);
    if (!a || !b) {
        return {};
    }
    const auto line = LineThroughPoints(*a, *b);
    if (!line) {
        return {};
    }
    if (const auto* curve = NativeEdge(shell, edge)) {
        /*
         * SolidCore straight() measures the distance to the projection on the
         * original chord. Normalizing before projection changes borderline results.
         */
        const auto   chord  = *b - *a;
        const double square = glm::dot(chord, chord);
        for (const auto h : curve->Controls()) {
            if (!(h.w > 0.)) {
                return {};
            }
            const auto   point = glm::dvec3(h) / h.w;
            const double t     = glm::dot(point - *a, chord) / square;
            if (!(glm::distance(*a + t * chord, point) <= 1.e-5)) {
                return {};
            }
        }
    }
    return line;
}

/**
 * @brief Validates the whole connected path and selects the incoming piece at a join.
 * @param pieces Nonempty chain borrowed for the duration of the call.
 * @param fraction Fraction of total arc length in the closed unit interval.
 * @return Point and unit tangent or no value for a gap, invalid length or undefined direction.
 */
std::optional<DatumLine> PointAlongCurves(std::span<const CurveInterval> pieces, double fraction) {
    if (pieces.empty() || !(fraction >= 0. && fraction <= 1.)) {
        return {};
    }
    std::vector<double> ends;
    ends.reserve(pieces.size());
    std::optional<glm::dvec3> previous;
    double                    total = 0.;
    for (const auto& [ref, range] : pieces) {
        const auto& curve  = ref.get();
        const auto  length = ArcLength(curve, range);
        if (!length || !(*length > 0.) ||
            !(total + *length > total && std::isfinite(total + *length))) {
            return {};
        }
        const auto start = curve.Point(range.x);
        if (!start || (previous && !(glm::distance(*previous, *start) <= 1.e-5))) {
            return {};
        }
        previous = curve.Point(range.y);
        if (!previous) {
            return {};
        }
        total += *length;
        ends.push_back(total);
    }
    if (!(total > 1.e-5)) {
        return {};
    }

    const auto target = fraction * total;
    const auto index =
        std::size_t(std::lower_bound(ends.begin(), ends.end(), target) - ends.begin());
    const auto& [curve, range] = pieces[index];
    const auto distance        = target - (index ? ends[index - 1] : 0.);
    const auto pieceLength     = ends[index] - (index ? ends[index - 1] : 0.);
    const auto sample = Detail::LocateOnCurve(curve.get(), range, pieceLength, distance, false);
    if (!sample || !sample->tangent_) {
        return {};
    }
    return DatumLine{sample->point_, *sample->tangent_};
}

/**
 * @brief Samples a shared edge by physical length in its stored orientation.
 * @param shell Borrowed boundary.
 * @param edge Shared edge index.
 * @param fraction Fraction of length in the closed unit interval.
 * @return Point and unit tangent or no value for invalid or singular geometry.
 */
std::optional<DatumLine>
PointAlongEdge(const Boundary& shell, std::size_t edge, double fraction) noexcept {
    if (!(fraction >= 0. && fraction <= 1.)) {
        return {};
    }
    if (const auto* curve = NativeEdge(shell, edge)) {
        const auto length = ArcLength(*curve);
        if (!length || !(*length > 1.e-5)) {
            return {};
        }
        const auto sample = Detail::LocateOnCurve(
            *curve, curve->Space().Range(), *length, fraction * *length, false);
        if (!sample || !sample->tangent_) {
            return {};
        }
        return DatumLine{sample->point_, *sample->tangent_};
    }
    const auto line = EdgeLine(shell, edge);
    const auto p    = shell.EdgePoint(edge, fraction);
    if (!line || !p) {
        return {};
    }
    return DatumLine{*p, line->direction_};
}

}
