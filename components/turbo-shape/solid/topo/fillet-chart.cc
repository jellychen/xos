/**
 * @file fillet-chart.cc
 * @brief Recovers both Hermite parameter curves from the shared spatial stations.
 * @details Adapted from NVIDIA USD BRep SmSurfaceDropLib and SmCone. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "fillet-chart.h"
#include "fillet-separation.h"
#include "wall-trim.h"
#include "solid/query/roll-chart.h"
#include "solid/curve/curve-partition.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {

using Point = glm::dvec3;

/**
 * @brief Builds the rational quarter circle at each end of the clipped generator.
 * @param wall Cylindrical support from the free end to the highest rail.
 * @param first Unit radius at U zero.
 * @param last Unit radius at U one.
 * @param base V at the complete end.
 * @param top V at the opposite extremum.
 * @return Quadratic by linear tensor with the original parameter range.
 */
Surface Quarter(const AxialForm& wall, Point first, Point last, double base, double top) {
    const double lo = std::min(base, top), hi = std::max(base, top);
    auto         u = Basis::Uniform(2);
    auto         v = Basis::Adopt(1, {lo, lo, hi, hi});
    if (!u || !v) {
        return {};
    }
    Tensor net{
        {std::move(*u), std::move(*v)},
        {}
    };
    net.controls_.reserve(6);
    first *= wall.radius_;
    last *= wall.radius_;
    for (unsigned row = 0; row < 2; ++row) {
        const bool atTop  = (row == 0) == (top < base);
        const auto origin = atTop ? wall.origin_ + wall.height_ * wall.z_ : wall.origin_;
        net.controls_.emplace_back(origin + first, 1.);
        net.controls_.push_back(glm::dvec4(origin + first + last, 1.) / std::numbers::sqrt2);
        net.controls_.emplace_back(origin + last, 1.);
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Checks the three normal-distance probes of SmDropPt::TestSpanAccuracy.
 * @details The axial coordinate is affine and is represented exactly by the cubic.
 * The component perpendicular to the radial line is the remaining drop error.
 * @param row Spatial Bezier polygon.
 * @param a UV position and scaled outgoing tangent.
 * @param b UV position and scaled incoming tangent pointing back along the curve.
 * @param wall Original cylinder.
 * @param first Unit vector at U zero.
 * @param last Unit vector at U one.
 * @return True when all three drops satisfy the fillet edge tolerance.
 */
bool Accurate(
    std::span<const glm::dvec4> row,
    const glm::dvec4&           a,
    const glm::dvec4&           b,
    const AxialForm&            wall,
    Point                       first,
    Point                       last) {
    for (double t : {.25, .5, .75}) {
        const double s = 1. - t;
        const double x = s * s * s, y = 3. * s * s * t, z = 3. * s * t * t, w = t * t * t;
        const auto   p = Point(x * row[0] + y * row[1] + z * row[2] + w * row[3]) - wall.origin_;
        const double u = x * a.x + y * (a.x + a.z) + z * (b.x + b.z) + w * b.x;
        const double v = 1. - u, term = std::numbers::sqrt2 * u * v;
        const double cosine = v * v + term, sine = u * u + term;
        const double error = glm::dot(p, last) * cosine - glm::dot(p, first) * sine;
        if (!(std::abs(error) < 4.e-5 * (cosine + u * u))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Drops a polynomial cubic to one rational quadrant, leaf by leaf.
 * @details The derivative of the angular projection uses the distance to the axis
 * at the dropped station. At a cache split this differs from the nominal radius.
 * @param trace Shared spatial spline, in either direction.
 * @param wall Validated quarter cylinder.
 * @param first Initial unit radius.
 * @param last Final unit radius.
 * @param base V of the free end.
 * @param slope V increment per unit axial distance.
 * @return Piecewise Hermite UV curve or no value for an unsupported trace.
 */
std::optional<Curve> ParameterCurve(
    const Curve&     trace,
    const AxialForm& wall,
    Point            first,
    Point            last,
    double           base,
    double           slope) {
    const auto points = trace.Controls();
    if (std::ranges::any_of(points, [](const auto& p) { return p.w != 1.; })) {
        return {};
    }
    const auto              range = trace.Space().Range();
    std::vector<glm::dvec4> poles;
    std::vector<double>     knots(4, range.x);
    poles.reserve(points.size() + 6);
    knots.reserve(points.size() + 10);
    const auto project = [&](Point point, Point delta) {
        const auto   p = point - wall.origin_;
        const double x = glm::dot(p, first), y = glm::dot(p, last);
        const double radius = std::sqrt(x * x + y * y);
        const double u      = y / (y + (radius + x - y) / std::numbers::sqrt2);
        const double v      = base + slope * glm::dot(p, wall.z_);
        const double a      = 1. - u;
        const auto   rate =
            (x * glm::dot(delta, last) - y * glm::dot(delta, first)) / (radius * radius);
        const auto du = rate * (a * a + std::numbers::sqrt2 * a * u + u * u) / std::numbers::sqrt2;
        return glm::dvec4{u, v, du, slope * glm::dot(delta, wall.z_)};
    };
    const auto drop =
        [&](const auto& self, glm::dvec2 span, std::span<const glm::dvec4> row) -> void {
        if (poles.size() + 3 > 10000 || knots.back() != span.x || WorkScope::Cancelled()) {
            return;
        }
        const auto a = project(Point(row[0]), Point(row[1] - row[0]));
        const auto b = project(Point(row[3]), Point(row[2] - row[3]));
        if (!Accurate(row, a, b, wall, first, last) &&
            span.y - span.x >= (range.y - range.x) / 8000.) {
            const double mid = (span.x + span.y) * .5;
            if (!(mid > span.x && mid < span.y)) {
                return;
            }
            const auto x = .5 * (row[0] + row[1]), y = .5 * (row[1] + row[2]),
                       z = .5 * (row[2] + row[3]);
            const auto p = .5 * (x + y), q = .5 * (y + z), center = .5 * (p + q);
            self(self, {span.x, mid}, std::array{row[0], x, p, center});
            self(self, {mid, span.y}, std::array{center, q, z, row[3]});
            return;
        }
        if (poles.empty()) {
            poles.emplace_back(a.x, a.y, 0., 1.);
        }
        poles.emplace_back(a.x + a.z, a.y + a.w, 0., 1.);
        poles.emplace_back(b.x + b.z, b.y + b.w, 0., 1.);
        poles.emplace_back(b.x, b.y, 0., 1.);
        knots.insert(knots.end(), 3, span.y);
    };
    const auto append = [&](glm::dvec2 span, double, std::span<const glm::dvec4> row) {
        drop(drop, span, row);
    };
    const double divisor = std::min(250., 30. * double(trace.Space().Knots().size() - 1));
    if (!CurvePartition(15., append).Build(trace, range, divisor) || knots.back() != range.y) {
        return {};
    }
    knots.push_back(range.y);
    auto space = Basis::Adopt(3, std::move(knots));
    return space ? Curve::Adopt(std::move(*space), std::move(poles)) : std::nullopt;
}

/**
 * @brief Assembles the chart for one side of a verified unequal-radius corner.
 * @param surface Current cylinder with its optional original rolling frame.
 * @param other Perpendicular adjacent cylinder.
 * @param trace Common spatial spline in stored order.
 * @return Rational support and ordered boundary on success.
 */
std::optional<FilletChart>
Build(const Surface& surface, const AxialForm& other, const Curve& trace) {
    const auto&  wall         = std::get<AxialForm>(*surface.Form());
    const auto   poles        = trace.Controls();
    const auto   side         = other.z_;
    const bool   contactFirst = glm::dot(Point(poles.front() - poles.back()), side) < 0.;
    const auto   contact      = Point(contactFirst ? poles.front() : poles.back()) - wall.origin_;
    const double height       = glm::dot(contact, wall.z_);
    const auto   common       = glm::normalize(contact - height * wall.z_);
    const double length       = height + other.radius_;
    const auto   direction    = glm::abs(wall.z_);
    const int    mainAxis     = direction.x >= direction.y && direction.x >= direction.z ? 0
                                : direction.y >= direction.z                             ? 1
                                                                                         : 2;
    const bool   ascending    = wall.z_[mainAxis] > 0.;
    const double base         = ascending ? .25 : .75;
    const double slope        = (ascending ? .5 : -.5) / length;
    const double top          = base + slope * wall.height_;
    const bool   rollForward  = glm::dot(glm::cross(side, common), wall.z_) > 0.;
    const bool   sideFirst    = ascending == rollForward;
    const auto   first = sideFirst ? side : common, last = sideFirst ? common : side;
    auto         curve = ParameterCurve(trace, wall, first, last, base, slope);
    if (!curve) {
        return {};
    }
    const auto split = Point(contactFirst ? curve->Controls().back() : curve->Controls().front());
    const auto end   = Point(contactFirst ? curve->Controls().front() : curve->Controls().back());
    if (contactFirst != rollForward) {
        curve = curve->ReversedChecked();
        if (!curve) {
            return {};
        }
    }
    // A caller can reuse a cylinder on a different quadrant in Body::FromPatches.
    // Its fitted sweep is valid only for the two radial rays and span of this trim.
    const auto* roll = RollChart::Find(surface);
    if (roll) {
        const auto& frame     = roll->cylinder_;
        const auto  origin    = frame.origin_ + (base * roll->length_) * roll->axis_;
        const auto  tolerance = 1.e-10 * (1. + length + wall.radius_);
        if (!(glm::distance(frame.du_, first) <= 1.e-10 &&
              glm::distance(frame.dv_, last) <= 1.e-10 &&
              glm::distance(roll->axis_, ascending ? wall.z_ : -wall.z_) <= 1.e-10 &&
              glm::distance(origin, wall.origin_) <= tolerance &&
              std::abs(roll->radius_ - wall.radius_) <= tolerance &&
              std::abs(roll->length_ - 2. * length) <= tolerance)) {
            roll = nullptr;
        }
    }
    const double low = std::min(base, top);
    auto         support =
        roll ? roll->Trim(low, std::max(base, top)) : Quarter(wall, first, last, base, top);
    FilletChart chart{std::move(support), {}, low};
    if (!chart.support_) {
        return {};
    }

    /*
     * Follow the two axial rails and the full quadrant. Only the larger roll
     * keeps a short circular segment between the side rail and the split.
     */
    const double               u = sideFirst ? 0. : 1.;
    const std::array<Point, 4> path{
        end, Point{end.x,    base, 0.},
         Point{    u,    base, 0.},
         Point{    u, split.y, 0.}
    };
    const unsigned count = wall.radius_ > other.radius_ ? 4 : 3;
    chart.boundary_.reserve(count + 1);
    chart.boundary_.push_back(std::move(*curve));
    const auto vertex = [&](unsigned i) { return i == count ? split : path[i]; };
    for (unsigned i = 0; i < count; ++i) {
        const unsigned j    = rollForward ? count - i : i;
        auto           line = Curve::Line(vertex(j), vertex(rollForward ? j - 1 : j + 1));
        if (!line) {
            return {};
        }
        chart.boundary_.push_back(std::move(*line));
    }
    return chart;
}

}

std::optional<unsigned>
FilletChart::SharedUse(const Boundary& shell, unsigned face, double epsilon) {
    const auto& g    = *shell.geometry_;
    const auto& loop = shell.loops_[shell.faces_[face].first_];
    for (unsigned i = loop.first_; i < loop.first_ + loop.size_; ++i) {
        const auto& use = shell.uses_[i];
        if (g.sides_[i] != kProfileArc || g.sides_[use.twin_] != kProfileArc) {
            continue;
        }
        const auto mate = shell.loops_[shell.uses_[use.twin_].loop_].face_;
        if (!IsFilletMitre(shell, face, mate, epsilon)) {
            return {};
        }
        return i;
    }
    return {};
}

std::optional<FilletChart> FilletChart::Create(const Boundary& shell, unsigned shared) {
    const auto& g    = *shell.geometry_;
    const auto& use  = shell.uses_[shared];
    const auto  face = shell.loops_[use.loop_].face_;
    const auto  mate = shell.loops_[shell.uses_[use.twin_].loop_].face_;
    return Build(
        g.surfaces_[face], std::get<AxialForm>(*g.surfaces_[mate].Form()), *g.curves_[use.edge_]);
}

}
