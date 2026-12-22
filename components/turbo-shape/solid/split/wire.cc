/**
 * @file wire.cc
 * @brief Evaluates spatial lines, arcs and rational Bezier spans for split tools.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "wire.h"

#include "solid/affine/orthogonal.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point    = glm::dvec3;
using Pole     = glm::dvec4;
using Controls = std::span<const Pole>;

/**
 * @brief Rotates the initial radial offset around the world axis.
 * @param arc Valid circular span.
 * @param angle Travel from the start, in radians.
 * @return World position with the original axial component.
 */
Point ArcPoint(const SpatialArc& arc, double angle) noexcept {
    auto axis = arc.axis_;
    (void)Unitize(axis);
    const auto offset = (std::cos(arc.start_) * arc.reference_ +
                         std::sin(arc.start_) * glm::cross(axis, arc.reference_)) *
                        arc.radius_;
    const auto c = std::cos(angle);
    return arc.center_ + offset * c + glm::cross(axis, offset) * std::sin(angle) +
           axis * (glm::dot(axis, offset) * (1. - c));
}

/**
 * @brief Reduces one bounded homogeneous control row by de Casteljau interpolation.
 * @param controls One through ten poles.
 * @param t Fraction of the span in the unit interval.
 * @return Final homogeneous point.
 */
Pole Evaluate(Controls controls, double t) noexcept {
    std::array<Pole, 10> row;
    std::copy(controls.begin(), controls.end(), row.begin());
    for (std::size_t count = controls.size(); count > 1; --count) {
        for (std::size_t i = 1; i < count; ++i) {
            row[i - 1] = row[i - 1] * (1. - t) + row[i] * t;
        }
    }
    return row.front();
}

/**
 * @brief Stores the homogeneous derivative row once per integration.
 */
struct Hodograph {
    /**
     * @brief Borrowed span and unprojected derivative poles in unit coordinates.
     */
    Controls            controls_;
    std::array<Pole, 9> derivative_;

    /**
     * @brief Builds the degree-scaled first differences.
     * @param controls Checked homogeneous span.
     */
    explicit Hodograph(Controls controls) : controls_(controls) {
        const auto degree = controls.size() - 1;
        for (std::size_t i = 0; i < degree; ++i) {
            derivative_[i] = (controls[i + 1] - controls[i]) * double(degree);
        }
    }

    /**
     * @brief Applies the rational quotient rule before taking a speed or unit tangent.
     * @param t Unit parameter.
     * @return World derivative per unit parameter.
     */
    Point Tangent(double t) const noexcept {
        const auto h = Evaluate(controls_, t);
        const auto d = Evaluate(Controls(derivative_).first(controls_.size() - 1), t);
        return (Point(d) * h.w - Point(h) * d.w) * (1. / (h.w * h.w));
    }

    /**
     * @brief Integrates speed by the eight-point Gauss rule in ascending node order.
     * @param a Start parameter.
     * @param b End parameter.
     * @return Arc length on the requested interval.
     */
    double Length(double a, double b) const noexcept {
        /*
         * Positive abscissae and corresponding weights. The first four nodes
         * are the negatives in reverse order to preserve the reduction order.
         */
        constexpr std::array nodes{
            .1834346424956498, .525532409916329, .7966664774136267, .9602898564975362};
        constexpr std::array weights{
            .362683783378362, .3137066458778873, .22238103445337447, .10122853629037626};
        const double mid = .5 * (a + b), half = .5 * (b - a);
        double       length = 0.;
        for (int j = -4; j < 4; ++j) {
            const int    i = j < 0 ? -1 - j : j;
            const double x = j < 0 ? -nodes[i] : nodes[i];
            length += weights[i] * half * glm::length(Tangent(mid + half * x));
        }
        return length;
    }

    /**
     * @brief Accumulates the fixed path length table used by endpoint inversion.
     * @return Cumulative lengths at all seventeen stations.
     */
    std::array<double, 17> Table() const noexcept {
        std::array<double, 17> table{};
        for (unsigned i = 0; i < 16; ++i) {
            table[i + 1] = table[i] + Length(i / 16., (i + 1) / 16.);
        }
        return table;
    }
};

/**
 * @brief Chooses a uniform chord count from the second differences of weighted poles.
 * @param controls Positive homogeneous span.
 * @param tolerance World-space chord tolerance.
 * @return Number of chords in the inclusive range one to 512.
 */
unsigned Chords(Controls controls, double tolerance) noexcept {
    const double n    = double(controls.size() - 1);
    double       bend = 0., weight = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < controls.size(); ++i) {
        weight = std::min(weight, controls[i].w);
        if (i >= 2) {
            bend = std::max(
                bend, glm::length(Point(controls[i - 2] - controls[i - 1] * 2. + controls[i])));
        }
    }
    bend = bend * n * std::max(n - 1., 1.) / std::max(weight, 1.e-12);
    return unsigned(
        std::clamp(std::ceil(std::sqrt(bend / (8. * std::max(tolerance, 1.e-9)))), 1., 512.));
}

}

/**
 * @brief Rejects invalid spans before using fixed-size control arrays.
 * @param wire Wire and sweep direction.
 * @return Validated view with an oriented unit sweep.
 */
std::optional<SweptCurve> CheckedWire(SweptCurve wire) noexcept {
    if (wire.segments_.empty() || wire.segments_.size() > 4096 || !Unitize(wire.along_)) {
        return {};
    }
    for (const auto& span : wire.segments_) {
        if (const auto* arc = std::get_if<SpatialArc>(&span)) {
            const double angle = arc->end_ - arc->start_;
            if (!(angle > 0. && angle <= 2. * std::numbers::pi + 1.e-12 && arc->radius_ > 0. &&
                  std::abs(glm::dot(arc->axis_, arc->axis_) - 1.) <= 1.e-10 &&
                  std::abs(glm::dot(arc->reference_, arc->reference_) - 1.) <= 1.e-10 &&
                  std::abs(glm::dot(arc->axis_, arc->reference_)) <= 1.e-12)) {
                return {};
            }
        } else if (const auto* curve = std::get_if<Curve>(&span)) {
            const auto poles = curve->Controls();
            if (poles.size() < 2 || poles.size() > 10 ||
                poles.size() != curve->Space().Degree() + 1) {
                return {};
            }
            for (auto pole : poles) {
                if (!(pole.w > std::numeric_limits<double>::min()) ||
                    !Finite(Point(pole) / pole.w)) {
                    return {};
                }
            }
        }
        if (!Finite(WireEnd(span, false)) || !Finite(WireEnd(span, true))) {
            return {};
        }
    }
    return wire;
}

/**
 * @brief Reads the actual geometric endpoint without sampling the interior.
 * @param span Checked wire segment.
 * @param end Select the last point.
 * @return Endpoint in world coordinates.
 */
Point WireEnd(const PlacedSegment& span, bool end) noexcept {
    if (const auto* line = std::get_if<SpatialLine>(&span)) {
        return (*line)[end];
    }
    if (const auto* arc = std::get_if<SpatialArc>(&span)) {
        return ArcPoint(*arc, end ? arc->end_ - arc->start_ : 0.);
    }
    const auto row = std::get<Curve>(span).Controls();
    const auto q   = end ? row.back() : row.front();
    return Point(q) / q.w;
}

/**
 * @brief Locates the endpoint tangent using the same length inversion as a path sample.
 * @param span Checked wire segment.
 * @param end Select the last sample.
 * @return Unit direction along the path or no value for a stationary endpoint.
 */
std::optional<Point> WireTangent(const PlacedSegment& span, bool end) noexcept {
    Point tangent;
    if (const auto* line = std::get_if<SpatialLine>(&span)) {
        tangent = line->back() - line->front();
    } else if (const auto* arc = std::get_if<SpatialArc>(&span)) {
        tangent = glm::cross(arc->axis_, WireEnd(span, end) - arc->center_);
    } else {
        const Hodograph path(std::get<Curve>(span).Controls());
        const auto      table = path.Table();
        if (!std::isfinite(table.back())) {
            return {};
        }
        const double target = end ? table.back() : 0.;
        const auto   interval =
            std::upper_bound(table.begin(), table.end(), target) - table.begin() - 1;
        const auto   i  = std::min<std::ptrdiff_t>(interval, 15);
        const double a  = i / 16.;
        double       lo = a, hi = (i + 1) / 16.;
        for (unsigned step = 0; step < 60; ++step) {
            const auto middle = .5 * (lo + hi);
            if (table[i] + path.Length(a, middle) < target) {
                lo = middle;
            } else {
                hi = middle;
            }
        }
        tangent = path.Tangent(.5 * (lo + hi));
    }
    return Unitize(tangent) ? std::optional(tangent) : std::nullopt;
}

/**
 * @brief Adds finite segment lengths in travel order.
 * @param spans Checked wire.
 * @return Path length used for closed-loop sampling.
 */
double WireLength(std::span<const PlacedSegment> spans) noexcept {
    double total = 0.;
    for (const auto& span : spans) {
        double length;
        if (const auto* line = std::get_if<SpatialLine>(&span)) {
            length = glm::distance(line->front(), line->back());
        } else if (const auto* arc = std::get_if<SpatialArc>(&span)) {
            length = glm::distance(WireEnd(span, false), arc->center_) * (arc->end_ - arc->start_);
        } else {
            length = Hodograph(std::get<Curve>(span).Controls()).Table().back();
        }
        if (std::isfinite(length)) {
            total += length;
        }
    }
    return total;
}

/**
 * @brief Starts at the first endpoint and appends chords in parameter order.
 * @param spans Checked wire segments.
 * @param tolerance World-space chord deviation.
 * @param limit Maximum number of returned points, including the initial point.
 * @return Empty on overflow or a nonfinite point.
 */
std::vector<Point>
WireSamples(std::span<const PlacedSegment> spans, double tolerance, std::size_t limit) {
    if (spans.empty() || limit <= spans.size() || !(tolerance > 0. && std::isfinite(tolerance))) {
        return {};
    }
    std::vector<Point> points;
    points.reserve(spans.size() + 1);
    points.push_back(WireEnd(spans.front(), false));
    for (const auto& span : spans) {
        if (points.size() == limit) {
            return {};
        }
        if (const auto* line = std::get_if<SpatialLine>(&span)) {
            points.push_back(line->back());
        } else if (const auto* arc = std::get_if<SpatialArc>(&span)) {
            const auto r     = glm::distance(WireEnd(span, false), arc->center_);
            const auto angle = arc->end_ - arc->start_;
            const auto step  = r > tolerance ? 2. * std::acos(1. - tolerance / r) : angle;
            const auto count =
                unsigned(std::clamp(std::ceil(angle / std::max(1.e-6, step)), 1., 512.));
            if (count > limit - points.size()) {
                return {};
            }
            for (unsigned i = 1; i <= count; ++i) {
                points.push_back(ArcPoint(*arc, angle * i / count));
            }
        } else {
            const auto controls = std::get<Curve>(span).Controls();
            const auto count    = Chords(controls, tolerance);
            if (count > limit - points.size()) {
                return {};
            }
            for (unsigned i = 1; i <= count; ++i) {
                const auto q     = Evaluate(controls, double(i) / count);
                const auto point = Point(q) / q.w;
                if (!Finite(point)) {
                    return {};
                }
                points.push_back(point);
            }
        }
    }
    return points;
}

}
