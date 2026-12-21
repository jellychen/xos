/**
 * @file fit.cc
 * @brief Fits open and cyclic planar samples to bounded cubic splines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "fit.h"

#include "solid/nurbs/reverse-knots.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Limits match the bounded planar fitting input.
 */
constexpr std::size_t kMaxControls = 16384;

/**
 * @brief Checks the periodic interpolation envelope.
 * @param p Candidate planar coordinate.
 * @return True for coordinates inside the model bound.
 */
bool Bounded(glm::dvec2 p) noexcept {
    return std::abs(p.x) < 1.e9 && std::abs(p.y) < 1.e9;
}

/**
 * @brief Measures one chord with scaling before squaring.
 * @param delta Difference between adjacent points.
 * @return Length with the natural interpolation floor.
 */
double Chord(glm::dvec2 delta) noexcept {
    return std::max(std::hypot(delta.x, delta.y), 1.e-9);
}

/**
 * @brief Solves for second derivatives and builds Hermite spans in local unit parameters.
 * @param points Interpolation samples.
 * @param periodic True for a closed path with a repeated endpoint.
 * @return Hermite data or no value for invalid or unstable systems.
 */
std::optional<std::vector<PlanarCubic>> Interpolate(
    std::span<const glm::dvec2> points,
    bool                        periodic) {
    if (points.size() > kMaxControls || (periodic && !CheckPeriodic(points))) {
        return {};
    }
    if (points.size() < 2) {
        return std::vector<PlanarCubic>{};
    }

    /*
     * Store the diagonal and chord together. The third right-hand side
     * solves the cyclic rank-one correction with the same factorization.
     */
    const auto              n = points.size() - 1;
    std::vector<glm::dvec2> bands(n + 1, glm::dvec2(0.));
    std::vector<glm::dvec3> rhs(n + 1, glm::dvec3(0.));
    for (std::size_t i = 0; i < n; ++i) {
        const double h = Chord(points[i + 1] - points[i]);
        if (!std::isfinite(h)) {
            return {};
        }
        bands[i].x = h;
    }
    const auto first = periodic ? 0u : 1u;
    for (std::size_t i = first; i < n; ++i) {
        const auto j = i ? i - 1 : n - 1;
        const auto a = bands[j].x, b = bands[i].x;
        bands[i].y = 2. * (a + b);
        rhs[i] =
            glm::dvec3(6. * ((points[i + 1] - points[i]) / b - (points[i] - points[j]) / a), 0.);
    }
    const auto gamma = -bands.front().y, corner = bands[n - 1].x;
    if (periodic) {
        bands[0].y -= gamma;
        bands[n - 1].y -= corner * corner / gamma;
        rhs[0].z     = gamma;
        rhs[n - 1].z = corner;
    }
    for (std::size_t i = first + 1; i < n; ++i) {
        const auto multiplier = bands[i - 1].x / bands[i - 1].y;
        bands[i].y -= multiplier * bands[i - 1].x;
        rhs[i] -= multiplier * rhs[i - 1];
    }
    for (std::size_t i = n; i > first;) {
        --i;
        if (!(bands[i].y > 0. && std::isfinite(bands[i].y))) {
            return {};
        }
        rhs[i] = (rhs[i] - bands[i].x * rhs[i + 1]) / bands[i].y;
    }
    if (periodic) {
        const auto correction = rhs[0] + rhs[n - 1] * (corner / gamma);
        const auto divisor    = 1. + correction.z;
        if (!(std::abs(divisor) > 1.e-12)) {
            return {};
        }
        const glm::dvec3 factor(glm::dvec2(correction) / divisor, 0.);
        for (auto& row : rhs) {
            row -= factor * row.z;
        }
        rhs[n] = rhs.front();
    }

    std::vector<PlanarCubic> result;
    result.reserve(n);
    for (std::size_t i = 0; i < n; ++i) {
        const glm::dvec2 a(rhs[i]), b(rhs[i + 1]);
        const auto       delta = points[i + 1] - points[i];
        const auto       h     = bands[i].x;
        const auto       u     = delta - (2. * a + b) * (h * h / 6.);
        const auto       v     = delta + (a + 2. * b) * (h * h / 6.);
        if (!std::isfinite(u.x) || !std::isfinite(u.y) || !std::isfinite(v.x) ||
            !std::isfinite(v.y)) {
            return {};
        }
        result.push_back({points[i], points[i + 1], u, v});
    }
    return result;
}

/**
 * @brief Recovers a compact cubic only when every reconstructed coefficient agrees.
 * @param pieces Chord-parameterized cubic spans.
 * @return Compact spline or no value if the knot spacing loses precision.
 */
std::optional<UVSpline> Compact(std::span<const PlanarCubic> pieces) {
    std::vector<double> knots(4, 0.);
    knots.reserve(pieces.size() + 7);
    double scale = 1.;
    for (const auto& p : pieces) {
        const auto next = knots.back() + Chord(p[3] - p[0]);
        if (!(next > knots.back() && std::isfinite(next))) {
            return {};
        }
        knots.push_back(next);
        for (const auto q : p) {
            scale = std::max({scale, std::abs(q.x), std::abs(q.y)});
        }
    }
    const auto last = knots.back();
    knots.insert(knots.end(), 3, last);
    const auto              width = [&](std::size_t i) { return knots[i + 4] - knots[i + 3]; };
    std::vector<glm::dvec2> poles;
    poles.reserve(pieces.size() + 3);
    poles.push_back(pieces.front()[0]);
    poles.push_back(pieces.front()[1]);
    for (std::size_t i = 1; i < pieces.size(); ++i) {
        const double a = width(i - 1), b = width(i);
        const auto&  p = a > b ? pieces[i - 1] : pieces[i];
        const auto   x = a > b ? p[2] : p[1], y = a > b ? p[1] : p[2];
        poles.push_back(x + (x - y) * (std::min(a, b) / std::max(a, b)));
    }
    poles.push_back(pieces.back()[2]);
    poles.push_back(pieces.back()[3]);

    /*
     * The convex hull of the coefficient differences bounds the whole
     * segment, including points between the interpolation samples.
     */
    const double tolerance = 128. * std::numeric_limits<double>::epsilon() * scale;
    const auto   matches   = [&](glm::dvec2 x, glm::dvec2 y) {
        return glm::length(x - y) <= tolerance;
    };
    glm::dvec2 previous{};
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const double a = i ? width(i - 1) : 0., b = width(i), c = width(i + 1);
        const auto   delta = poles[i + 2] - poles[i + 1];
        const auto   u     = poles[i + 1] + delta * (a / (a + b + c)),
                   v       = poles[i + 2] - delta * (c / (a + b + c));
        const auto start   = i ? previous + (u - previous) * (a / (a + b)) : poles[0];
        if (!matches(start, pieces[i][0]) || !matches(u, pieces[i][1]) ||
            !matches(v, pieces[i][2])) {
            return {};
        }
        previous = v;
    }
    return UVSpline::Create(knots, poles);
}

/**
 * @brief Preserves original cubic controls at full-multiplicity joints.
 * @param pieces Nonempty sequence of connected cubics.
 * @return Clamped spline or no value for a nonfinite control.
 */
std::optional<UVSpline> Joined(std::span<const PlanarCubic> pieces) {
    std::vector<double>     knots(4, 0.);
    std::vector<glm::dvec2> poles{pieces.front()[0]};
    knots.reserve(3 * pieces.size() + 5);
    poles.reserve(3 * pieces.size() + 1);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        poles.insert(poles.end(), pieces[i].begin() + 1, pieces[i].end());
        knots.insert(knots.end(), 3, double(i + 1));
    }
    knots.push_back(double(pieces.size()));
    return UVSpline::Create(knots, poles);
}
}

/**
 * @brief Checks explicit clamped fit metadata without allocating a spline.
 * @param count Number of input controls.
 * @param degree Degree from one through nine.
 * @param knots Full knot vector.
 * @param weights Empty for polynomial controls.
 * @param limit Maximum permitted controls, at most 16384.
 * @return True for a bounded continuous polynomial or positive-weight rational spline.
 */
bool CheckControl(
    std::size_t             count,
    unsigned                degree,
    std::span<const double> knots,
    std::span<const double> weights,
    std::size_t             limit) noexcept {
    if (!degree || degree > 9 || count <= degree || count > limit || limit > kMaxControls ||
        knots.size() != count + degree + 1) {
        return false;
    }
    const double a = knots.front(), b = knots.back();
    if (!(a < b && std::isfinite(b - a))) {
        return false;
    }
    for (std::size_t i = 0; i < knots.size(); ++i) {
        if (i <= degree) {
            if (knots[i] != a) {
                return false;
            }
        } else if (i >= count) {
            if (knots[i] != b) {
                return false;
            }
        } else if (!(knots[i] >= knots[i - 1] && knots[i] > knots[i - degree] && knots[i] < b)) {
            return false;
        }
    }
    if (weights.empty()) {
        return true;
    }
    if (weights.size() != count ||
        std::ranges::any_of(weights, [](double x) { return !(x > 0. && std::isfinite(x)); })) {
        return false;
    }
    const auto [lo, hi] = std::ranges::minmax(weights);
    return hi / lo <= 1.e12;
}

/**
 * @brief Lifts planar controls to normalized homogeneous spatial poles.
 * @param points Finite planar controls.
 * @param weights Positive matching weights or an empty span.
 * @return Owned controls or no value for invalid weights or coordinates.
 */
std::optional<std::vector<glm::dvec4>> HomogeneousControls(
    std::span<const glm::dvec2> points,
    std::span<const double>     weights) {
    if (!weights.empty() && weights.size() != points.size()) {
        return {};
    }
    const auto              scale = weights.empty() ? 1. : std::ranges::max(weights);
    std::vector<glm::dvec4> result;
    result.reserve(points.size());
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto w = weights.empty() ? 1. : weights[i] / scale;
        if (!(w > 0. && std::isfinite(w) && std::isfinite(points[i].x) &&
              std::isfinite(points[i].y))) {
            return {};
        }
        result.emplace_back(points[i] * w, 0., w);
    }
    return result;
}

/**
 * @brief Reverses weights and reflects knots across the full outer interval.
 * @param knots Original knots.
 * @param weights Original weights or an empty span.
 * @return Owned reversed knots and weights.
 */
std::pair<std::vector<double>, std::vector<double>> ReversedMetadata(
    std::span<const double> knots,
    std::span<const double> weights) {
    return {Detail::ReverseKnots(knots), std::vector<double>(weights.rbegin(), weights.rend())};
}

/**
 * @brief Checks exact closure and three distinct samples with regular chords.
 * @param points Cyclic sequence including its repeated endpoint.
 * @return True for a usable bounded periodic sequence.
 */
bool CheckPeriodic(std::span<const glm::dvec2> points) noexcept {
    if (points.size() < 4 || points.size() > kMaxControls || points.front() != points.back()) {
        return false;
    }
    bool third = false;
    for (std::size_t i = 1; i < points.size(); ++i) {
        if (!Bounded(points[i]) || !(Chord(points[i] - points[i - 1]) > 1.e-9)) {
            return false;
        }
        third |= points[i] != points[0] && points[i] != points[1];
    }
    return third;
}

/**
 * @brief Interpolates an open sequence with natural endpoint conditions.
 * @param points Finite ordered fit samples.
 * @return Hermite tuples of start, end and both local tangents, empty optional on failure.
 */
std::optional<std::vector<PlanarCubic>> NaturalSpans(std::span<const glm::dvec2> points) {
    return Interpolate(points, false);
}

/**
 * @brief Builds cubic Bezier spans from a shared chord-length solve.
 * @param points Ordered fit samples.
 * @param periodic Require repeated endpoints and cyclic second derivatives.
 * @return Four controls per span or no value on failure.
 */
std::optional<std::vector<PlanarCubic>> FitBeziers(
    std::span<const glm::dvec2> points,
    bool                        periodic) {
    auto spans = Interpolate(points, periodic);
    if (!spans) {
        return {};
    }
    for (auto& span : *spans) {
        span = {span[0], span[0] + span[2] / 3., span[1] - span[3] / 3., span[1]};
        if (periodic && !std::ranges::all_of(span, Bounded)) {
            return {};
        }
    }
    return spans;
}

/**
 * @brief Converts fit points into clamped splines with a per-entity budget.
 * @param points At least two fit samples.
 * @param periodic Use cyclic endpoint conditions.
 * @param limit Control budget from four through 16384 per output curve.
 * @return Owned curves in path order or no value for an invalid fit.
 */
std::optional<std::vector<UVSpline>>
FitSplines(std::span<const glm::dvec2> points, bool periodic, std::size_t limit) {
    if (limit < 4 || limit > kMaxControls || points.size() < 2) {
        return {};
    }
    const auto spans = FitBeziers(points, periodic);
    if (!spans) {
        return {};
    }
    std::vector<UVSpline>        result;
    std::span<const PlanarCubic> remaining(*spans);
    while (!remaining.empty()) {
        auto group = remaining.first(std::min(remaining.size(), limit - 3));
        remaining  = remaining.subspan(group.size());
        if (auto compact = Compact(group)) {
            result.push_back(std::move(*compact));
            continue;
        }
        while (!group.empty()) {
            const auto count  = std::min(group.size(), (limit - 1) / 3);
            auto       spline = Joined(group.first(count));
            if (!spline) {
                return {};
            }
            result.push_back(std::move(*spline));
            group = group.subspan(count);
        }
    }
    return result;
}

}
