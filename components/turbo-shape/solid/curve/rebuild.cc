/**
 * @file rebuild.cc
 * @brief Fits clamped spatial splines within a model-space displacement budget.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "rebuild.h"

#include "deviation.h"
#include "span-gap.h"

#include "solid/datum/points.h"
#include "solid/nurbs/basis-rows.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
/*
 * Keep products separate from sums so near-tied residuals follow the reference split order.
 */
#if defined(__clang__)
#pragma clang fp contract(off)
#endif

using Point     = glm::dvec3;
using Pair      = glm::dvec2;
using Direction = std::optional<Point>;

/**
 * @brief One normal-equation row with the two direction columns and their solutions.
 */
struct Row {
    /**
     * @brief Free control and its response to the endpoint reaches.
     */
    Point value_{0.};
    Pair  coupling_{0.}, response_{0.};
};

/**
 * @brief Factors the positive definite band once and solves all five right sides.
 * @param band Symmetric coefficients in the lower half of a band with centered diagonals.
 * @param width Degree plus one.
 * @param rows Right sides replaced by solutions.
 * @return True when every pivot is usable.
 */
bool Solve(std::span<double> band, unsigned width, std::span<Row> rows) noexcept {
    const auto at = [&](std::size_t i, std::size_t j) -> double& {
        return band[i * (2 * width - 1) + width - 1 + j - i];
    };
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto stop = std::min(i + width, rows.size());
        for (auto j = i; j < stop; ++j) {
            const auto first = j + 1 > width ? j + 1 - width : 0;
            double     upper = 0., lower = 0.;
            for (auto k = first; k < i; ++k) {
                upper += at(i, k) * at(k, j);
                lower += at(j, k) * at(k, i);
            }
            at(i, j) = at(j, i) - upper;
            if (i == j) {
                if (!(at(i, i) >= 1.e-9)) {
                    return false;
                }
            } else {
                at(j, i) = (at(j, i) - lower) / at(i, i);
            }
        }
        Point value(0.);
        Pair  response(0.);
        for (auto j = i + 1 > width ? i + 1 - width : 0; j < i; ++j) {
            value += at(i, j) * rows[j].value_;
            response += at(i, j) * rows[j].response_;
        }
        rows[i].value_ -= value;
        rows[i].response_ = rows[i].coupling_ - response;
    }
    for (std::size_t i = rows.size(); i-- > 0;) {
        Point value(0.);
        Pair  response(0.);
        for (auto j = i + 1; j < std::min(rows.size(), i + width); ++j) {
            value += at(i, j) * rows[j].value_;
            response += at(i, j) * rows[j].response_;
        }
        const auto inv    = 1. / at(i, i);
        rows[i].value_    = inv * rows[i].value_ - inv * value;
        rows[i].response_ = inv * rows[i].response_ - inv * response;
    }
    return true;
}

/**
 * @brief Computes just the active basis row on a known span, with bounded division factors.
 * @param knots Native spline knots.
 * @param span Index of the nonempty interval.
 * @param degree Polynomial degree.
 * @param t Parameter on the interval.
 * @param b Output coefficients in control order.
 */
void Weights(
    std::span<const double> knots,
    std::size_t             span,
    unsigned                degree,
    double                  t,
    std::array<double, 17>& b) noexcept {
    b[0] = 1.;
    for (unsigned level = 1; level <= degree; ++level) {
        double carry = 0.;
        for (unsigned i = 0; i < level; ++i) {
            const double left  = t - knots[span + 1 - level + i];
            const double right = knots[span + 1 + i] - t;
            const double delta = left + right;
            const auto   w     = b[i];
            b[i]               = carry + w * (right / delta);
            carry              = w * (left / delta);
        }
        b[level] = carry;
    }
}

/**
 * @brief Samples only a new span, including its right break for left-sided evaluation.
 * @param source Unit-weight source curve.
 * @param a First parameter.
 * @param b Last parameter.
 * @param samples Spatial points with the parameter in the fourth component.
 * @return False if the samples collapse or evaluation overflows.
 */
bool Sample(const Curve& source, double a, double b, std::span<glm::dvec4> samples) noexcept {
    const auto& space    = source.Space();
    const auto  knots    = space.Knots();
    const auto  d        = space.Degree();
    double      previous = a;
    auto        span     = Detail::SupportSpan(space, a);
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const double u = double(i + 1) / samples.size();
        const double t = i + 1 == samples.size() ? b : (1. - u) * a + u * b;
        if (!(t > previous && (i + 1 == samples.size() || t < b))) {
            return false;
        }
        previous = t;
        while (knots[span + 1] < t) {
            ++span;
        }
        std::array<double, 17> basis;
        Weights(knots, span, d, t, basis);
        Point p(0.);
        for (unsigned j = 0; j <= d; ++j) {
            p += basis[j] * Point(source.Controls()[span - d + j]);
        }
        if (!Detail::Finite(p)) {
            return false;
        }
        samples[i] = {p, t};
    }
    return true;
}

/**
 * @brief Fits one knot vector by least squares with fixed ends and optional direction constraints.
 * @param source Polynomial spatial curve.
 * @param space Trial clamped basis.
 * @param start Unit direction at the start.
 * @param end Unit direction at the finish.
 * @param samples Cached source points and their native parameters.
 * @param reaches Signed lengths of the two constrained endpoint legs.
 * @return Fitted curve or no value for an ill-conditioned or undersampled system.
 */
std::optional<Curve> Fit(
    const Curve&                source,
    Basis&&                     space,
    Direction                   start,
    Direction                   end,
    std::span<const glm::dvec4> samples,
    Pair&                       reaches) {
    const auto             d  = space.Degree();
    const auto             k  = space.Knots();
    const auto             n  = space.Count() - 1;
    const std::size_t      lo = start ? 2 : 1, hi = end ? n - 1 : n;
    const Point            origin = (start || end) ? Point(source.Controls().front()) : Point(0.);
    const Point            last   = Point(source.Controls().back()) - origin;
    std::array<Row, 16>    local;
    std::array<double, 96> coefficients;
    std::vector<Row>       large;
    std::vector<double>    extra;
    const auto             count = hi - lo, entries = count * (2 * d + 1);
    if (count > local.size()) {
        large.resize(count);
    }
    if (entries > coefficients.size()) {
        extra.resize(entries);
    }
    auto rows = large.empty() ? std::span(local).first(count) : std::span(large);
    auto band = extra.empty() ? std::span(coefficients).first(entries) : std::span(extra);
    if (extra.empty()) {
        std::ranges::fill(band, 0.);
    }
    double     aa = 0., bb = 0., ab = 0.;
    Point      ra(0.), rb(0.);
    const auto accumulate = [&]<unsigned Degree>() {
        const auto d     = Degree ? Degree : space.Degree();
        const auto steps = 2 * d + 3;
        for (std::size_t span = d; span <= n; ++span) {
            const auto first = span - d;
            for (unsigned s = 1; s <= steps; ++s) {
                if (span == n && s == steps) {
                    break;
                }
                const auto&            sample = samples[first * steps + s - 1];
                std::array<double, 17> b;
                Weights(k, span, d, sample.w, b);
                const auto coefficient = [&](std::size_t i) {
                    return i >= first && i <= first + d ? b[i - first] : 0.;
                };
                const auto a0 = start ? coefficient(1) : 0., a1 = end ? coefficient(n - 1) : 0.;
                auto       left = coefficient(0), right = coefficient(n);
                if (!start && !end) {
                    if (!first) {
                        left = 1.;
                        for (unsigned level = 0; level < d; ++level) {
                            left = (k[d + 1] - sample.w) * (left / (k[d + 1] - k[d]));
                        }
                    }
                    if (span == n) {
                        right = 1.;
                        for (unsigned level = 0; level < d; ++level) {
                            right = ((sample.w - k[n]) * right) / (k[n + 1] - k[n]);
                        }
                    }
                }
                const auto residual = (Point(sample) - origin) -
                                      left * (Point(source.Controls().front()) - origin) -
                                      (right + a1) * last;
                aa += a0 * a0;
                ab += a0 * a1;
                bb += a1 * a1;
                ra += a0 * residual;
                rb += a1 * residual;
                const auto begin = std::max(first, lo), stop = std::min(first + d + 1, hi);
                for (auto i = begin; i < stop; ++i) {
                    const auto w   = b[i - first];
                    auto&      row = rows[i - lo];
                    row.value_ += w * residual;
                    row.coupling_ += w * Pair(a0, a1);
                    for (auto j = begin; j <= i; ++j) {
                        band[(i - lo) * (2 * d + 1) + d + j - i] += w * b[j - first];
                    }
                }
            }
        }
    };
    switch (d) {
    case 2:  accumulate.template operator()<2>(); break;
    case 3:  accumulate.template operator()<3>(); break;
    case 4:  accumulate.template operator()<4>(); break;
    case 5:  accumulate.template operator()<5>(); break;
    default: accumulate.template operator()<0>(); break;
    }
    if (!Solve(band, d + 1, rows)) {
        return {};
    }

    /*
     * Eliminate the free controls first. Only the two signed leg lengths remain.
     */
    for (const auto& r : rows) {
        aa -= r.coupling_.x * r.response_.x;
        ab -= r.coupling_.x * r.response_.y;
        bb -= r.coupling_.y * r.response_.y;
        ra -= r.coupling_.x * r.value_;
        rb -= r.coupling_.y * r.value_;
    }
    const Point left = start.value_or(Point(0.)), right = -end.value_or(Point(0.));
    aa = start ? aa : 1.;
    bb = end ? bb : 1.;
    ab *= glm::dot(left, right);
    const auto x = glm::dot(ra, left), y = glm::dot(rb, right);
    if (!(aa >= 1.e-9 && bb - ab * ab / aa >= 1.e-9)) {
        return {};
    }
    reaches.y                 = (y - ab * x / aa) / (bb - ab * ab / aa);
    reaches.x                 = (x - ab * reaches.y) / aa;
    const auto              v = left * reaches.x, w = right * reaches.y;
    std::vector<glm::dvec4> poles(n + 1);
    poles.front() = source.Controls().front();
    poles.back()  = source.Controls().back();
    if (start) {
        poles[1] = {origin + v, 1.};
    }
    if (end) {
        poles[n - 1] = {Point(poles.back()) + w, 1.};
    }
    for (std::size_t i = lo; i < hi; ++i) {
        const auto& r = rows[i - lo];
        poles[i]      = {origin + (r.value_ - r.response_.x * v - r.response_.y * w), 1.};
    }
    return Curve::Adopt(std::move(space), std::move(poles));
}

/**
 * @brief Checks the angle of a stored endpoint leg after conversion to model coordinates.
 * @param leg Displacement of the first or final leg.
 * @param direction Required unit direction.
 * @return True for a positive leg holding the direction to a ten-thousandth of a degree.
 */
bool Held(Point leg, Point direction) noexcept {
    const auto v = UnitDirection(leg);
    return v && std::atan2(glm::length(glm::cross(*v, direction)), glm::dot(*v, direction)) <
                    std::numbers::pi / 1800000.;
}

/**
 * @brief Reparameterizes the fitted spline while charging knot rounding against the error budget.
 * @param fit Accepted native fit.
 * @param bound Native displacement bound.
 * @param tolerance Maximum model-space displacement.
 * @return Unit-domain curve and conservative bound, or no value on loss of a break.
 */
std::optional<CurveChange> Normalize(Curve&& fit, double bound, double tolerance) {
    const auto& space = fit.Space();
    const auto  range = space.Range();
    if (range == Pair(0., 1.)) {
        return CurveChange{std::move(fit), bound};
    }
    const auto          k     = space.Knots();
    const auto          d     = space.Degree();
    const auto          poles = fit.Controls();
    std::vector<double> knots;
    knots.reserve(k.size());
    double error = 0.;
    for (std::size_t i = 0; i < k.size(); ++i) {
        const auto t = (k[i] - range.x) / (range.y - range.x);
        if (i && k[i] != k[i - 1] && !(t > knots.back())) {
            return {};
        }
        knots.push_back(t);
    }
    /*
     * The derivative control hull bounds changes due to moving any one blossom argument.
     */
    for (std::size_t i = 1; i < poles.size(); ++i) {
        const auto speed =
            double(d) * glm::length(Point(poles[i] - poles[i - 1])) / (knots[i + d] - knots[i]);
        if (!std::isfinite(speed)) {
            return {};
        }
        error = std::max(error, speed * Detail::Gamma(8 * d));
    }
    if (!(bound + error <= tolerance)) {
        return {};
    }
    const auto basis = Basis::Adopt(d, std::move(knots));
    if (!basis) {
        return {};
    }
    auto out = Curve::Create(*basis, poles);
    if (!out) {
        return {};
    }
    return CurveChange{std::move(*out), bound + error};
}
}

/**
 * @brief Fits a unit-domain polynomial spline by bisecting the worst interval until its bound fits.
 * @param source Clamped unit-weight spline.
 * @param degree Requested degree from one to sixteen.
 * @param tolerance Positive maximum displacement at corresponding parameters.
 * @param start Optional outgoing tangent at the start.
 * @param end Optional incoming tangent at the finish.
 * @param limit Control budget up to 4096.
 * @return Rebuilt curve and error bound, or no value for unsupported data or unmet constraints.
 */
std::optional<CurveChange> RebuildWithin(
    const Curve&              source,
    unsigned                  degree,
    double                    tolerance,
    std::optional<glm::dvec3> start,
    std::optional<glm::dvec3> end,
    std::size_t               limit) {
    if (!degree || degree > 16 || !(tolerance > 0. && std::isfinite(tolerance)) || limit > 4096 ||
        (degree < 2 && (start || end))) {
        return {};
    }
    const auto range = source.Space().Range();
    const auto k     = source.Space().Knots();
    if (range != Pair(k.front(), k.back())) {
        return {};
    }

    const Point origin(source.Controls().front());
    for (auto p : source.Controls()) {
        const auto v    = Point(p) - origin;
        const auto size = std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
        if (p.w != 1. || size * (8. * Detail::Gamma(12)) > tolerance) {
            return {};
        }
    }

    const auto orient = [&](Direction& direction, bool tail) {
        if (!direction) {
            return true;
        }
        direction      = UnitDirection(*direction);
        const auto jet = source.Jet(tail ? range.y : range.x, 1, tail);
        return direction && jet && glm::dot((*jet)[1], *direction) >= 0.;
    };
    if (!orient(start, false) || !orient(end, true)) {
        return {};
    }
    std::vector<double> breaks{range.x, range.y};
    if (degree == 2 && start && end) {
        breaks.insert(breaks.begin() + 1, std::midpoint(range.x, range.y));
    }
    if (breaks.size() + degree - 1 > limit) {
        return {};
    }
    const auto              steps = 2 * degree + 3;
    std::vector<glm::dvec4> samples(steps * (breaks.size() - 1));
    for (std::size_t i = 0; i + 1 < breaks.size(); ++i) {
        if (!Sample(
                source, breaks[i], breaks[i + 1], std::span(samples).subspan(i * steps, steps))) {
            return {};
        }
    }
    while (breaks.size() + degree - 1 <= limit) {
        std::vector<double> knots;
        knots.reserve(2 * degree + breaks.size());
        knots.resize(degree, range.x);
        knots.insert(knots.end(), breaks.begin(), breaks.end());
        knots.insert(knots.end(), degree, range.y);
        auto space = Basis::Adopt(degree, std::move(knots));
        if (!space) {
            return {};
        }
        Pair reach(0.), worst;
        auto fit = Fit(source, std::move(*space), start, end, samples, reach);
        if (!fit) {
            return {};
        }
        const auto bound = CurveDistance(source, *fit, &worst);
        if (!bound) {
            return {};
        }
        const bool first = start && !(reach.x > 0.), last = end && !(reach.y > 0.);
        if (!first && !last && *bound <= tolerance) {
            const auto p = fit->Controls();
            if ((start && !Held(Point(p[1] - p[0]), *start)) ||
                (end && !Held(Point(p.back() - p[p.size() - 2]), *end))) {
                return {};
            }
            return Normalize(std::move(*fit), *bound, tolerance);
        }
        const auto it = first  ? breaks.begin() + 1
                        : last ? breaks.end() - 1
                               : std::ranges::upper_bound(breaks, worst.x);
        if (it == breaks.end()) {
            return {};
        }
        const auto mid = std::midpoint(*(it - 1), *it);
        if (!(mid > *(it - 1) && mid < *it)) {
            return {};
        }
        if (breaks.size() + degree > limit) {
            return {};
        }
        const auto offset = std::size_t(it - breaks.begin() - 1) * steps;
        samples.insert(samples.begin() + offset, steps, glm::dvec4(0.));
        auto changed = std::span(samples).subspan(offset, 2 * steps);
        if (!Sample(source, *(it - 1), mid, changed.first(steps)) ||
            !Sample(source, mid, *it, changed.last(steps))) {
            return {};
        }
        breaks.insert(it, mid);
    }
    return {};
}

/**
 * @brief Bounds fit point errors and chord deviation of connected spatial cubic pieces.
 * @param pieces Adjacent Bezier polygons sharing exact endpoints.
 * @param near Pairs of junction index and nearby observation.
 * @return Separate deviation and bulge bounds or no value on invalid input.
 */
std::optional<FitBounds> FitSplineBounds(
    std::span<const SpatialCubic>                       pieces,
    std::span<const std::pair<std::size_t, glm::dvec3>> near) noexcept {
    if (pieces.empty() || pieces.size() > 33333) {
        return {};
    }
    const auto magnitude = [](Point p) {
        return std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
    };
    const auto valid  = [&](Point p) { return Detail::Finite(p) && magnitude(p) <= 1.e9; };
    const auto origin = pieces.front()[0];
    double     size = 0., local = 0., gap = 0., deviation = 0.;
    auto       prior = origin;
    for (const auto& piece : pieces) {
        if (prior != piece[0]) {
            return {};
        }
        for (auto p : piece) {
            if (!valid(p)) {
                return {};
            }
            size  = std::max(size, magnitude(p));
            local = std::max(local, magnitude(p - origin));
        }
        const auto edge = piece[3] - piece[0];
        for (unsigned i = 1; i <= 2; ++i) {
            const auto v = (piece[i] - piece[0]) - (double(i) / 3.) * edge;
            gap          = std::max(gap, std::hypot(v.x, v.y, v.z));
        }
        prior = piece[3];
    }
    for (const auto& [i, q] : near) {
        if (i > pieces.size() || !valid(q)) {
            return {};
        }
        const auto v = (i ? pieces[i - 1][3] : origin) - q;
        deviation    = std::max(deviation, std::hypot(v.x, v.y, v.z));
    }
    const double error =
        near.empty() ? 0.
                     : (deviation * (1. + Detail::Gamma(8)) + 2. * Detail::Gamma(40) * size) *
                           (1. + Detail::Gamma(2));
    return FitBounds{error, gap * (1. + Detail::Gamma(10)) + Detail::Gamma(96) * local};
}

}
