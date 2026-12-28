/**
 * @file fillet-roll.cc
 * @brief Recovers a cylindrical blend and its polar section from two straight rails.
 * @details Adapted from NVIDIA USD BRep SmFilletSolver, SmCone and SmAxis2Placement. See
 * solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "fillet-roll.h"

#include "solid/affine/orthogonal.h"
#include "solid/curve/arc-corner.h"
#include "solid/curve/recognition.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

namespace XOS::TS::Solid::Detail {
namespace {

using Point   = glm::dvec3;
using Pole    = glm::dvec4;
using Section = std::array<Pole, 3>;

/**
 * @brief Largest absolute model coordinate of an endpoint with unit weight.
 * @param p Homogeneous endpoint.
 * @return Scale for the arc test.
 */
double Magnitude(Pole p) noexcept {
    return std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
}

/**
 * @brief Builds one end of the temporary cone patch using intersecting endpoint tangents.
 * @param frame Orthonormal circle axes and center.
 * @param radius Radius at the extended start.
 * @param angle Positive span in radians.
 * @return Three weighted quadratic poles.
 */
Section ArcPoles(const PlaneForm& frame, double radius, double angle) noexcept {
    const auto& [origin, x, y] = frame;
    const double cosine = std::cos(angle), sine = std::sin(angle);
    const auto   a      = origin + radius * x + (radius * 0.) * y;
    const auto   b      = origin + (radius * cosine) * x + (radius * sine) * y;
    const auto   middle = ArcCorner(a, -0. * x + y, b, -sine * x + cosine * y);
    const auto   weight = std::cos(.5 * angle);
    return {Pole(a, 1.), Pole(weight * middle, weight), Pole(b, 1.)};
}

/**
 * @brief Computes the small angle between two similarly oriented fitted axes.
 * @param a First unit direction.
 * @param b Second unit direction.
 * @return Angle in radians near parallelism or pi when the directions cannot match.
 */
double AxisDeviation(Point a, Point b) noexcept {
    const double aa = glm::dot(a, a), bb = glm::dot(b, b);
    if (aa <= 1.e-24 || bb <= 1.e-24 || glm::dot(a, b) <= 0.) {
        return std::numbers::pi;
    }
    const auto cross = glm::cross(a, b);
    return std::asin(std::sqrt(glm::dot(cross, cross) / aa / bb));
}

/**
 * @brief Checks the end and middle isocurves before constructing a right-handed cylinder.
 * @param bottom Initial weighted section.
 * @param top Final weighted section.
 * @return Recovered chart before projection of the polar origin or no value on failure.
 */
std::optional<RollChart> RecognizeRoll(const Section& bottom, const Section& top) {
    const auto basis = Basis::Uniform(2);
    if (!basis) {
        return {};
    }
    const auto tolerance = 1.e-10 * (1. + Magnitude(bottom.front()) + Magnitude(top.back()));
    const auto fit       = [&](const Section& poles, double& degrees) -> std::optional<SpatialArc> {
        const auto curve = Curve::Create(*basis, poles);
        return curve ? CircleAtTolerance(*curve, tolerance, degrees) : std::nullopt;
    };
    double     lowerAngle{}, upperAngle{}, midAngle{};
    const auto upper = fit(top, upperAngle);
    const auto lower = fit(bottom, lowerAngle);
    if (!upper || !lower || std::abs(lowerAngle - upperAngle) > 1.e-6 ||
        !(AxisDeviation(upper->reference_, lower->reference_) <= 1.e-6) ||
        std::abs(lower->radius_ - upper->radius_) >= 1.e-12 * (1. + lower->radius_)) {
        return {};
    }
    auto             axis      = upper->center_ - lower->center_;
    const double     height    = glm::length(axis);
    constexpr double kParallel = 1.e-6 * (std::numbers::pi / 180.);
    if (height < 1.e-6 || !Unitize(axis) || !(AxisDeviation(axis, lower->axis_) < kParallel)) {
        return {};
    }

    Section middle;
    for (std::size_t i = 0; i < middle.size(); ++i) {
        middle[i] = .5 * bottom[i] + .5 * top[i];
    }
    const auto mid = fit(middle, midAngle);
    if (!mid || std::abs(.5 * (lower->radius_ + upper->radius_) - mid->radius_) > tolerance ||
        !(AxisDeviation(mid->axis_, axis) < kParallel)) {
        return {};
    }
    const auto projection = glm::dot(mid->center_ - upper->center_, axis) / glm::dot(axis, axis);
    if (glm::distance(upper->center_ + projection * axis, mid->center_) > tolerance) {
        return {};
    }

    const auto x = lower->reference_;
    auto       y = glm::cross(axis, x);
    if (std::abs(glm::dot(y, y) - 1.) > 1.e-14 && !Unitize(y)) {
        return {};
    }
    axis = glm::cross(x, y);
    if (!Unitize(axis)) {
        return {};
    }
    const PlaneForm placement{lower->center_, x, y};
    return RollChart{placement, placement, axis, lower->radius_, height, upperAngle};
}

/**
 * @brief Revolves the recovered generator and projects the polar origin onto the first section.
 * @param chart Recovered analytic cylinder.
 * @return Patch and two frames, or no value if the span cannot be represented.
 */
std::optional<FilletRoll> RevolveRoll(RollChart chart) {
    const auto& origin  = chart.cylinder_.origin_;
    auto        surface = chart.Trim(0., 1., true);
    const auto* net     = surface ? surface.ControlNet() : nullptr;
    if (!net || !chart.Supports(*net)) {
        return {};
    }
    const auto& poles   = net->controls_;
    const auto  section = Curve::Create(net->basis_[1], Section{poles[0], poles[2], poles[4]});
    if (!section) {
        return {};
    }
    const auto mid = section->Point(.5), first = section->Point(0.), last = section->Point(1.);
    if (!mid || !first || !last) {
        return {};
    }
    const auto offset      = [&](Point p) { return glm::dot(p - origin, chart.axis_); };
    const auto shift       = (offset(*mid) + offset(*first) + offset(*last)) / 3.;
    chart.polar_.origin_   = origin + shift * chart.axis_;
    const auto radius      = [&](Point p) { return glm::distance(p, chart.polar_.origin_); };
    const auto polarRadius = (radius(*first) + radius(*mid) + radius(*last)) / 3.;
    if (!(polarRadius > 0.) || !std::isfinite(polarRadius)) {
        return {};
    }
    return FilletRoll{std::move(surface), chart, polarRadius};
}

}

/**
 * @brief Extends three parallel segments by half their length at each end and fits a single-span
 * cylinder.
 * @param centers Centers of the rolling sphere in increasing generator order.
 * @param first Contact points on the first plane, paired with the centers.
 * @param second Contact points on the second plane in the same order.
 * @return Oriented cylindrical patch or no value for invalid rails or an unsupported section.
 */
std::optional<FilletRoll>
FilletRoll::Create(const Segment& centers, const Segment& first, const Segment& second) {
    const auto   span = centers[1] - centers[0];
    const auto   a = first[1] - first[0], b = second[1] - second[0];
    const auto   origin = centers[0] - .5 * span;
    const auto   axis   = (centers[1] + .5 * span) - origin;
    auto         x = (first[0] - .5 * a) - origin, y = (second[0] - .5 * b) - origin;
    const double length = glm::length(axis), radius = glm::length(x);
    const double tolerance = 1.e-10 * (1. + length + radius);
    if (!Finite(axis) || !Finite(x) || !Finite(y) || !std::isfinite(length + radius) ||
        length < 1.e-6 || radius < 1.e-12 || glm::distance(span, a) > tolerance ||
        glm::distance(span, b) > tolerance || std::abs(glm::length(y) - radius) > tolerance ||
        std::abs(glm::dot(x, axis)) > tolerance * length ||
        std::abs(glm::dot(y, axis)) > tolerance * length) {
        return {};
    }

    auto u = glm::cross(glm::cross(axis, x), axis);
    auto v = glm::cross(glm::cross(axis, y), axis);
    if (glm::dot(u, u) < 100. * 1.e-24 || glm::dot(v, v) < 100. * 1.e-24) {
        return {};
    }
    if (glm::dot(glm::cross(u, v), axis) < 0.) {
        std::swap(x, y);
        std::swap(u, v);
    }
    const auto dot    = glm::dot(u, v);
    const auto cosine = std::copysign(std::sqrt(dot * dot / glm::dot(u, u) / glm::dot(v, v)), dot);
    // This path fits one quadratic span at a right-angle corner.
    if (!std::isfinite(cosine) || std::abs(cosine) > 1.e-6) {
        return {};
    }
    const auto degrees = std::acos(cosine) * (180. / std::numbers::pi);
    y                  = glm::cross(axis, x);
    if (!Unitize(x) || !Unitize(y)) {
        return {};
    }

    // The temporary patch uses reciprocal multiplication to scale its three axes.
    auto z = glm::cross(x, y);
    z *= 1. / glm::length(z);
    x *= 1. / glm::length(x);
    y *= 1. / glm::length(y);
    const auto radians = std::numbers::pi * degrees / 180.;
    const auto bottom  = ArcPoles({origin, x, y}, radius, radians);
    const auto top     = ArcPoles({origin + length * z, x, y}, radius, radians);
    const auto chart   = RecognizeRoll(bottom, top);
    return chart ? RevolveRoll(*chart) : std::nullopt;
}

/**
 * @brief Extrapolates one intersection step and clips it to the unit square.
 * @param previous Last accepted position in the roll chart.
 * @param candidate Next corrected position before the mutual normal test.
 * @return A bounded seed borrowing this roll until its next edit, or no value outside the chart.
 */
std::optional<SurfaceSeed> FilletRoll::Predict(glm::dvec2 previous, glm::dvec2 candidate)
    const& noexcept {
    const auto inside = [](glm::dvec2 p) {
        return p.x >= 0. && p.x <= 1. && p.y >= 0. && p.y <= 1.;
    };
    if (!inside(previous) || !inside(candidate)) {
        return {};
    }
    const auto next = glm::clamp(candidate + (candidate - previous), 0., 1.);
    const auto low = glm::min(previous, next), high = glm::max(previous, next);
    const auto uv = low + .5 * (high - low);
    return SurfaceSeed{
        surface_, uv, std::array{glm::dvec2(low.x, high.x), glm::dvec2(low.y, high.y)}
    };
}

}
