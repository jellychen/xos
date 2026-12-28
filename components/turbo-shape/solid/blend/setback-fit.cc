/**
 * @file setback-fit.cc
 * @brief Fits the position and cross-boundary curves of an orthogonal setback corner.
 * @details Adapted from SMLib N_ApproxNurbsWithNonRatCrv, N_SrfReparamMultKnots,
 * N_BezCalcLength, SmTangentField and SmCurve::ApproximateCurve. See solid/NOTICE.
 */

#include "setback-fit.h"

#include "solid/curve/closest.h"
#include "solid/curve/joints.h"
#include "solid/nurbs/interpolate.h"
#include "solid/runtime/work-scope.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

namespace XOS::TS::Solid::Detail {
namespace {
using Point   = glm::dvec3;
using Pole    = glm::dvec4;
using Polygon = std::array<Point, 6>;
using Jet     = std::array<Point, 2>;

/**
 * @brief The corner's 4e-5 model tolerance is halved before the nonrational fit.
 */
constexpr double kApproximation = 2.e-5;

/**
 * @brief Samples a rational quadratic with inherited parameters and exact end derivatives.
 * @param curve Native section before the corner patch is constructed.
 * @return Cubic fit after the native knot-removal sweep, or the original polynomial.
 */
std::optional<Curve> Polynomial(const Curve& curve) {
    if (curve.Controls()[1].w == 1.) {
        return curve;
    }
    const auto start = curve.Jet(0.), middle = curve.Jet(.5), end = curve.Jet(1.);
    if (!start || !middle || !end) {
        return {};
    }
    const double maximum =
        std::max({glm::length((*start)[2]), glm::length((*middle)[2]), glm::length((*end)[2])});
    const auto   scale     = std::pow(1. / kApproximation, .34);
    const double divisions = std::ceil(scale * std::max(3., std::sqrt(.125 * maximum)));
    if (!(divisions > 0. && divisions + 7. < Basis::MaxKnots())) {
        return {};
    }
    const auto          count = static_cast<unsigned>(divisions);
    std::vector<double> parameters(count + 1);
    std::vector<Point>  points(count + 1);
    const double        step = 1. / divisions;
    for (unsigned i = 0; i <= count; ++i) {
        if (i % 256 == 0 && WorkScope::Cancelled()) {
            return {};
        }
        parameters[i] = i == count ? 1. : i * step;
        const auto p  = curve.Point(parameters[i]);
        if (!p) {
            return {};
        }
        points[i] = *p;
    }
    auto basis = EndInterpolationBasis(parameters, 3, CurveEnds::BOTH);
    if (!basis) {
        return {};
    }
    const auto fit =
        InterpolateWithDerivativesAt(points, {*basis, parameters}, (*start)[1], (*end)[1]);
    return fit ? RemoveKnots(*fit, kApproximation) : std::nullopt;
}

/**
 * @brief Bounds a polynomial Bezier length with its control polygon and chord.
 * @param p Cartesian controls.
 * @param degree Polynomial degree through five.
 * @param budget Remaining double-length error, replaced by the amount actually used.
 * @param sum Sum of upper and lower bounds over accepted leaves.
 * @param depth Number of bisections.
 * @return False on exhausted recursion.
 */
bool Measure(Polygon p, unsigned degree, double& budget, double& sum, unsigned depth) {
    double upper = 0.;
    for (unsigned i = 0; i < degree; ++i) {
        upper += glm::distance(p[i], p[i + 1]);
    }
    const auto lower      = glm::distance(p.front(), p[degree]);
    const auto difference = std::abs(upper - lower);
    if (difference <= budget) {
        sum += upper + lower;
        budget = difference;
        return true;
    }
    if (depth == 20) {
        return false;
    }
    Polygon first{}, last{};
    first[0]     = p[0];
    last[degree] = p[degree];
    for (unsigned i = 1; i <= degree; ++i) {
        for (unsigned j = 0; j <= degree - i; ++j) {
            p[j] = .5 * (p[j] + p[j + 1]);
        }
        first[i]         = p[0];
        last[degree - i] = p[degree - i];
    }
    double left = budget * .5;
    if (!Measure(first, degree, left, sum, depth + 1)) {
        return false;
    }
    double right = budget - left;
    if (!Measure(last, degree, right, sum, depth + 1)) {
        return false;
    }
    budget = left + right;
    return true;
}

/**
 * @brief Computes the parameter length and the independent centre construction length.
 * @param curve A nonrational edge through degree five.
 * @param parameterize Whether the curve was rational before fitting.
 * @return Two positive lengths or zero on failure.
 */
glm::dvec2 Measures(const Curve& curve, bool parameterize) {
    const auto pieces = curve.BezierPieces();
    if (pieces.empty()) {
        return {};
    }
    Point lo(curve.Controls().front()), hi = lo;
    for (auto p : curve.Controls()) {
        lo = glm::min(lo, Point(p));
        hi = glm::max(hi, Point(p));
    }
    const double span = glm::distance(lo, hi) / pieces.size();
    glm::dvec2   lengths{parameterize ? 0. : 1., 0.};
    for (const auto& piece : pieces) {
        Polygon    p{};
        const auto controls = piece.Controls();
        for (unsigned i = 0; i < controls.size(); ++i) {
            p[i] = Point(controls[i]);
        }
        const auto degree = piece.Space().Degree();
        if (parameterize) {
            double budget = 2. * span * 1.e-3, sum = 0.;
            if (!Measure(p, degree, budget, sum, 0)) {
                return {};
            }
            lengths.x += .5 * sum;
        }
        double budget = 2. * span * .05, sum = 0.;
        if (!Measure(p, degree, budget, sum, 0)) {
            return {};
        }
        lengths.y += .5 * sum;
    }
    return lengths;
}

/**
 * @brief Interpolates the prescribed directions and removes their cylinder-normal component.
 * @param section Exact section on the original ruled wall.
 * @param axis Unit direction of the cylindrical wall.
 * @param ends Averaged seam directions.
 * @param span Length of the original parameter domain.
 * @param u Original parameter.
 * @return Projected field at u or no value when the wall is singular.
 */
std::optional<Point>
Project(const Curve& section, Point axis, const Jet& ends, double span, double u) {
    constexpr double kEndpoint = 1.e-8 + 1.e-12;
    if (u < kEndpoint) {
        return ends.front();
    }
    if (u > span - kEndpoint) {
        return ends.back();
    }
    const auto t      = u / span;
    const auto weight = .5 * std::cos(t * std::numbers::pi) + .5;
    const auto vector = weight * ends[0] + (1. - weight) * ends[1];
    // Dropping this full natural edge gives a straight UV line. The normal
    // therefore comes from the original section at the same relative parameter.
    const auto tangent = section.Jet(t, 1);
    if (!tangent) {
        return {};
    }
    const auto cross = glm::cross(axis, (*tangent)[1]);
    const auto norm  = glm::dot(cross, cross);
    if (!(norm > 0.) || !std::isfinite(norm)) {
        return {};
    }
    const auto normal = glm::normalize(cross);
    return vector - glm::dot(vector, normal) * normal;
}

/**
 * @brief Gets the forward-difference tangent including the zero-tangent recovery at interval ends.
 * @param evaluate Projected tangent field.
 * @param u Original parameter.
 * @param width Signed width toward the opposite endpoint, zero at a new midpoint.
 * @return Position and derivative on the original domain or no value on projection failure.
 */
std::optional<Jet> Sample(const auto& evaluate, double u, double width) {
    constexpr double kDelta = 1.e-8;
    const auto       point = evaluate(u), next = evaluate(u + kDelta);
    if (!point || !next) {
        return {};
    }
    auto derivative = (*next - *point) / kDelta;
    for (double step = 1.e-4;
         width != 0. && step <= .5 && glm::dot(derivative, derivative) < 1.e-19;
         step *= 2.) {
        const auto v = u + step * width;
        const auto a = evaluate(v), b = evaluate(v + kDelta);
        if (!a || !b) {
            return {};
        }
        derivative = (*b - *a) / kDelta;
    }
    return Jet{*point, derivative};
}

/**
 * @brief Tests a Hermite fit at three interior samples, bisecting only unresolved spans.
 * @param evaluate Projection at a native parameter.
 * @param domain Size of the complete parameter domain.
 * @param range Current span.
 * @param a Initial field and derivative.
 * @param b Final field and derivative.
 * @param knots Expanded normalized knots.
 * @param poles Output Bezier controls.
 * @return False on an invalid fit or exhausted space.
 */
bool AppendField(
    const auto&          evaluate,
    double               domain,
    glm::dvec2           range,
    const Jet&           a,
    const Jet&           b,
    std::vector<double>& knots,
    std::vector<Pole>&   poles) {
    constexpr double          kAngular = std::numbers::pi / 18.;
    const double              h        = range.y - range.x;
    const std::array<Pole, 4> controls{
        Pole(a[0], 1.),
        Pole(a[0] + h * a[1] / 3., 1.),
        Pole(b[0] - h * b[1] / 3., 1.),
        Pole(b[0], 1.)};
    if (h >= domain / 1500. && h >= 1.e-12 * (1. + std::abs(range.y))) {
        const auto span = Curve::Create(Basis::Uniform(3).value(), controls);
        if (!span) {
            return false;
        }
        for (double t : {.25, .5, .75}) {
            const auto point = evaluate(range.x + t * h);
            if (!point) {
                return false;
            }
            const auto hit = LocalCurvePoint(*span, *point, t);
            if (!hit || hit->distance_ > kAngular) {
                const double m      = .5 * (range.x + range.y);
                const auto   middle = Sample(evaluate, m, 0.);
                return middle &&
                       AppendField(evaluate, domain, {range.x, m}, a, *middle, knots, poles) &&
                       AppendField(evaluate, domain, {m, range.y}, *middle, b, knots, poles);
            }
        }
    }
    if (knots.size() + 4 >= Basis::MaxKnots()) {
        return false;
    }
    knots.insert(knots.end(), 3, range.y / domain);
    poles.insert(poles.end(), controls.begin() + 1, controls.end());
    return true;
}

/**
 * @brief Interpolates each distinct interval of the fitted rim.
 * @param edge Nonrational approximation.
 * @param section Exact wall section or planar joining curve.
 * @param axis Cylinder direction or zero for a planar face.
 * @param ends Inward transverse vectors in traversal order.
 * @param domain Length of the pre-normalization interval.
 * @return Cubic Hermite field or a linear constant field on a planar support.
 */
std::optional<Curve>
CrossCurve(const Curve& edge, const Curve& section, Point axis, const Jet& ends, double domain) {
    if (axis == Point(0.)) {
        return Curve::Line(ends[0], ends[1]);
    }
    const auto evaluate = [&](double u) { return Project(section, axis, ends, domain, u); };
    const auto params   = edge.Space().Knots();
    std::vector<double> knots(4, 0.);
    std::vector<Pole>   poles{Pole(ends.front(), 1.)};
    knots.reserve(3 * params.size());
    poles.reserve(3 * params.size());
    for (unsigned i = edge.Space().Degree(); i < edge.Space().Count(); ++i) {
        const auto a = params[i] * domain, b = params[i + 1] * domain;
        if (a == b) {
            continue;
        }
        const auto first = Sample(evaluate, a, b - a), last = Sample(evaluate, b, a - b);
        if (!first || !last ||
            !AppendField(evaluate, domain, {a, b}, *first, *last, knots, poles)) {
            return {};
        }
    }
    knots.push_back(1.);
    auto basis = Basis::Adopt(3, std::move(knots));
    return basis ? Curve::Adopt(std::move(*basis), std::move(poles)) : std::nullopt;
}
}

/**
 * @brief Prepares aligned nonrational position and cross derivative splines.
 * @param curve Original section or connector.
 * @param start Initial transverse direction.
 * @param end Terminal transverse direction.
 * @param axis Cylinder direction or zero on planes.
 * @param reverse Whether to traverse the original curve in reverse during approximation.
 * @return The two unit-domain curves and their native length data, or failure.
 */
std::optional<SetbackFit>
FitSetback(const Curve& curve, Point start, Point end, Point axis, bool reverse) {
    if (curve.Space().Range() != glm::dvec2(0., 1.) || curve.Controls().size() < 3 ||
        curve.Controls().size() > 6 || curve.Space().Count() != curve.Space().Degree() + 1 ||
        WorkScope::Cancelled()) {
        return {};
    }
    const auto direction = reverse ? curve.ReversedChecked() : std::nullopt;
    if (reverse && !direction) {
        return {};
    }
    const auto& section = direction ? *direction : curve;
    auto        fit     = Polynomial(section);
    if (!fit) {
        return {};
    }
    const auto lengths = Measures(*fit, curve.Controls()[1].w != 1.);
    if (!(lengths.x > 0. && lengths.y > 0.)) {
        return {};
    }
    auto field =
        CrossCurve(*fit, section, axis, reverse ? Jet{end, start} : Jet{start, end}, lengths.x);
    if (!field) {
        return {};
    }
    if (reverse) {
        fit   = fit->ReversedChecked();
        field = field->ReversedChecked();
        if (!fit || !field) {
            return {};
        }
    }
    return SetbackFit{std::move(*fit), std::move(*field), lengths.x, lengths.y};
}

}
