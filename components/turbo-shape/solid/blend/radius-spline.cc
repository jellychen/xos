/**
 * @file radius-spline.cc
 * @brief Builds radius controls and evaluates laws with the native edge map.
 * @details Adapted from SolidCraft RadiusSpline and SMLib SmBSplineFilletLaw. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "radius-spline.h"

#include "radius-jet.h"
#include "solid/nurbs/basis-rows.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace XOS::TS::Solid {

namespace {
constexpr std::size_t kMaxControls = 100;

/**
 * @brief Collects control radii for an independent edit.
 * @param profile Scalar law stored in the X component.
 * @return Owned ordinates.
 */
std::vector<double> Radii(const Curve& profile) {
    std::vector<double> radii;
    radii.reserve(profile.Controls().size());
    for (const auto& pole : profile.Controls()) {
        radii.push_back(pole.x);
    }
    return radii;
}
}

/**
 * @brief Adopts a verified scalar law.
 * @param profile Validated curve.
 */
RadiusSpline::RadiusSpline(Curve&& profile) noexcept : profile_(std::move(profile)) {
}

/**
 * @brief Enforces the control and clamping contract before accepting a scalar curve.
 * @param degree Polynomial degree.
 * @param knots Full knot vector.
 * @param radii Control ordinates.
 * @return Verified law or no value.
 */
std::optional<RadiusSpline> RadiusSpline::Create(
    unsigned                degree,
    std::span<const double> knots,
    std::span<const double> radii) {
    const auto count = radii.size();
    if (degree < 1 || degree > 3 || count <= degree || count > kMaxControls ||
        knots.size() != count + degree + 1 || knots.front() != 0. || knots.back() != 1.) {
        return {};
    }
    auto space = Basis::Create(degree, knots);
    if (!space || knots[degree] != 0. || knots[count] != 1. ||
        (radii.front() == 0. && radii.back() == 0.)) {
        return {};
    }
    for (std::size_t i = degree + 1; i < count; ++i) {
        if (knots[i] == knots[i - degree]) {
            return {};
        }
    }

    std::vector<glm::dvec4> poles;
    poles.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        const auto r = radii[i];
        if (!(r > 1.e-6 && r < 1.e6) && !(r == 0. && (!i || i + 1 == count))) {
            return {};
        }
        poles.emplace_back(r, 0., 0., 1.);
    }
    auto curve = Curve::Adopt(std::move(*space), std::move(poles));
    if (!curve) {
        return {};
    }
    RadiusSpline law(std::move(*curve));
    /*
     * Positive controls bound a B-spline from below. Only a tapered end can enter
     * the exclusion zone.
     */
    if (radii.front() == 0. || radii.back() == 0.) {
        for (int i = 1; i < 200; ++i) {
            if (!(law.Evaluate(i / 200.).value_or(0.) > 1.e-6)) {
                return {};
            }
        }
    }
    return law;
}

/**
 * @brief Translates each pair of interpolation slopes into a cubic Bezier span.
 * @param points Ordered normalized stations.
 * @param smooth Fit cubic spans with a common first derivative.
 * @return Checked interpolating profile.
 */
std::optional<RadiusSpline> RadiusSpline::Through(std::span<const glm::dvec2> points, bool smooth) {
    const auto n = points.size();
    if (n < 2 || n > kMaxControls || points.front().x != 0. || points.back().x != 1.) {
        return {};
    }
    for (std::size_t i = 1; i < n; ++i) {
        if (!(points[i - 1].x < points[i].x)) {
            return {};
        }
    }

    const unsigned degree = smooth && n > 2 ? 3 : 1;
    const auto     count  = (n - 1) * degree + 1;
    if (count > kMaxControls) {
        return {};
    }
    std::vector<double> knots(degree + 1, 0.), radii{points.front().y};
    knots.reserve(count + degree + 1);
    radii.reserve(count);
    const auto slope = [&](std::size_t i) {
        const auto delta = points[std::min(n - 1, i + 1)] - points[i ? i - 1 : 0];
        return delta.y / delta.x;
    };
    for (std::size_t i = 1; i < n; ++i) {
        if (degree == 3) {
            const auto h = points[i].x - points[i - 1].x;
            radii.push_back(points[i - 1].y + slope(i - 1) * h / 3.);
            radii.push_back(points[i].y - slope(i) * h / 3.);
        }
        knots.insert(knots.end(), degree, points[i].x);
        radii.push_back(points[i].y);
    }
    knots.push_back(1.);
    return Create(degree, knots, radii);
}

/**
 * @brief Sorts stations stably and merges positions within the editor threshold.
 * @param points Normalized stations in pick order.
 * @param smooth Cubic interpolation request.
 * @return Checked profile or no value.
 */
std::optional<RadiusSpline> RadiusSpline::OfPoints(
    std::span<const glm::dvec2> points,
    bool                        smooth) {
    if (points.size() < 2 || points.size() > kMaxControls ||
        std::ranges::any_of(points, [](auto point) { return !(point.x >= 0. && point.x <= 1.); })) {
        return {};
    }
    std::vector<glm::dvec2> sorted(points.begin(), points.end());
    std::stable_sort(sorted.begin(), sorted.end(), [](auto a, auto b) {
        return a.x < b.x || (a.x == b.x && std::signbit(a.x) && !std::signbit(b.x));
    });
    std::size_t kept = 1;
    for (std::size_t i = 1; i < sorted.size(); ++i) {
        if (sorted[i].x - sorted[kept - 1].x >= 1.e-9) {
            sorted[kept++] = sorted[i];
        }
    }
    return Through(std::span(sorted).first(kept), smooth);
}

/**
 * @brief Averages the inner knots of each control's support.
 * @return One normalized abscissa per control.
 */
std::vector<double> RadiusSpline::Greville() const {
    const auto&         basis = profile_.Space();
    const auto          knots = basis.Knots();
    std::vector<double> result(basis.Count());
    for (std::size_t i = 0; i < result.size(); ++i) {
        const auto first = knots.begin() + i + 1;
        result[i]        = std::accumulate(first, first + basis.Degree(), 0.) / basis.Degree();
    }
    return result;
}

/**
 * @brief Clamps finite editor queries to the ends.
 * @param position Requested chain fraction.
 * @return Local radius or no value.
 */
std::optional<double> RadiusSpline::Evaluate(double position) const noexcept {
    if (!std::isfinite(position)) {
        return {};
    }
    /*
     * CreateCanonical without a weight table evaluates a polynomial law.
     * Dividing by a computed sum of unit weights changes its last bits.
     */
    const auto&           space = profile_.Space();
    const auto            t     = std::clamp(position, 0., 1.);
    const auto            span  = space.Span(t);
    std::array<double, 4> weights;
    if (!Detail::CurveWeights(space, span, t, weights)) {
        return {};
    }
    const auto controls = profile_.Controls().subspan(span - space.Degree());
    double     radius   = 0.;
    for (unsigned i = 0; i <= space.Degree(); ++i) {
        radius += weights[i] * controls[i].x;
    }
    return std::isfinite(radius) ? std::optional(radius) : std::nullopt;
}

/**
 * @brief Preserves the division and reversal order of SmBSplineFilletLaw.
 * @param parameter Bounded edge parameter.
 * @param interval Edge domain.
 * @param map Assigned fraction of the law.
 * @param reversed Whether to read the law against the edge.
 * @return Radius and two rescaled derivatives.
 */
std::optional<glm::dvec3> RadiusSpline::Jet(
    double     parameter,
    glm::dvec2 interval,
    glm::dvec2 map,
    bool       reversed) const noexcept {
    const auto span = interval.y - interval.x;
    if (!(span > 0. && std::isfinite(span) && parameter >= interval.x && parameter <= interval.y &&
          map.x >= 0. && map.x < map.y && map.y <= 1.)) {
        return {};
    }
    const auto scale    = span / (map.y - map.x);
    const auto t        = (reversed ? interval.y - parameter : parameter - interval.x) / span;
    const auto fraction = t == 0. ? map.x : t == 1. ? map.y : map.x + t * (map.y - map.x);
    /*
     * The mapped law uses the homogeneous control polygon constructor.
     * Its NL_LEFT convention selects the next polynomial at a knot.
     */
    return Detail::RadiusJet(profile_, fraction, scale, reversed);
}

/**
 * @brief Reflects positions about the midpoint and reverses the control order.
 * @return Checked reverse profile.
 */
std::optional<RadiusSpline> RadiusSpline::Reversed() const {
    const auto&         basis  = profile_.Space();
    const auto          source = basis.Knots();
    std::vector<double> knots(source.rbegin(), source.rend());
    for (auto& knot : knots) {
        knot = 1. - knot;
    }
    auto radii = Radii(profile_);
    std::ranges::reverse(radii);
    return Create(basis.Degree(), knots, radii);
}

/**
 * @brief Inserts a distinct knot with the original Boehm arithmetic.
 * @param position Interior position.
 * @return Refined law within the control budget.
 */
std::optional<RadiusSpline> RadiusSpline::Insert(double position) const {
    const auto& basis  = profile_.Space();
    const auto  degree = basis.Degree();
    const auto  source = basis.Knots();
    if (!(position > 1.e-6 && position < 1. - 1.e-6) || basis.Count() >= kMaxControls ||
        std::ranges::any_of(
            source, [position](double knot) { return std::abs(knot - position) < 1.e-6; })) {
        return {};
    }
    const auto          span = basis.Span(position);
    std::vector<double> knots;
    knots.reserve(source.size() + 1);
    knots.insert(knots.end(), source.begin(), source.begin() + span + 1);
    knots.push_back(position);
    knots.insert(knots.end(), source.begin() + span + 1, source.end());

    /*
     * N_CrvRefine computes the left coefficient first. The two unaffected
     * ranges meet the refined strip without moving the original polygon.
     */
    const auto          poles = profile_.Controls();
    std::vector<double> radii;
    radii.reserve(poles.size() + 1);
    for (std::size_t i = 0; i <= span - degree; ++i) {
        radii.push_back(poles[i].x);
    }
    for (auto i = span - degree + 1; i <= span; ++i) {
        const auto upper = source[i + degree];
        const auto left  = (upper - position) / (upper - source[i]);
        radii.push_back(left * poles[i - 1].x + (1. - left) * poles[i].x);
    }
    for (auto i = span; i < poles.size(); ++i) {
        radii.push_back(poles[i].x);
    }
    return Create(degree, knots, radii);
}

/**
 * @brief Removes the closest interior knot and selected radius.
 * @param index Interior control index.
 * @return Validated edited law.
 */
std::optional<RadiusSpline> RadiusSpline::Remove(std::size_t index) const {
    const auto& basis = profile_.Space();
    if (index == 0 || index >= basis.Count() - 1 || basis.Count() <= basis.Degree() + 1) {
        return {};
    }
    const double        target = Greville()[index];
    const auto          source = basis.Knots();
    auto                radii  = Radii(profile_);
    std::vector<double> knots(source.begin(), source.end());
    knots.erase(std::min_element(
        knots.begin() + basis.Degree() + 1,
        knots.begin() + basis.Count(),
        [target](double a, double b) { return std::abs(a - target) < std::abs(b - target); }));
    radii.erase(radii.begin() + index);
    return Create(basis.Degree(), knots, radii);
}

}
