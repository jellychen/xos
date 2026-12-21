/**
 * @file hermite.cc
 * @brief Fits cubic spans using a fourth derivative error budget.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "hermite.h"

#include <cmath>
#include <numeric>

namespace XOS::TS::Solid {

/**
 * @brief Bounds the fourth derivative of a composed curve.
 * @param curve Inner derivative bounds.
 * @param map Outer derivative bounds.
 * @return Upper bound with rounding allowance.
 */
double HermiteFourth(const DerivativeRates& curve, const DerivativeRates& map) noexcept {
    const auto [a, b, c, d] = curve;
    const double square     = a * a;
    const double value      = map[0] * d + map[1] * (4. * a * c + 3. * b * b) +
                         6. * map[2] * square * b + map[3] * square * square;
    return value * (1. + kHermiteRounding);
}

/**
 * @brief Bounds the pointwise cubic interpolation error.
 * @param step Parameter width.
 * @param fourth Fourth derivative bound.
 * @return Maximum error before control rounding.
 */
double HermiteRemainder(double step, double fourth) noexcept {
    const double square = step * step;
    return square * square / 384. * fourth * (1. + kHermiteRounding);
}

/**
 * @brief Bisects an interval until all subintervals meet the target.
 * @param bound Error bound callback, returning no value to request a split.
 * @param span Increasing parameter interval.
 * @param tolerance Finite nonnegative tolerance.
 * @return Ordered endpoints or no value when certification exhausts the budget.
 */
std::optional<std::vector<double>>
HermiteNodes(const SpanBound& bound, glm::dvec2 span, double tolerance) {
    if (!bound || !(span.x < span.y && std::isfinite(span.x) && std::isfinite(span.y) &&
                    tolerance >= 0. && std::isfinite(tolerance))) {
        return {};
    }
    constexpr std::size_t kLimit = 16384;
    std::vector<double>   nodes{span.x}, pending;
    double                right = span.y;
    for (;;) {
        const double left  = nodes.back();
        const auto   error = bound(left, right);
        if (error && *error >= 0. && *error <= tolerance) {
            nodes.push_back(right);
            if (pending.empty()) {
                return nodes;
            }
            right = pending.back();
            pending.pop_back();
        } else {
            const double mid = std::midpoint(left, right);
            if (!(left < mid && mid < right) || nodes.size() + pending.size() >= kLimit) {
                return {};
            }
            pending.push_back(right);
            right = mid;
        }
    }
}

/**
 * @brief Constructs Bezier controls from endpoint positions and native derivatives.
 * @param start First point.
 * @param outgoing Initial derivative.
 * @param end Final point.
 * @param incoming Final derivative.
 * @param step Parameter width.
 * @return Cubic control polygon.
 */
PlanarCubic HermiteCubic(
    glm::dvec2 start,
    glm::dvec2 outgoing,
    glm::dvec2 end,
    glm::dvec2 incoming,
    double     step) noexcept {
    const double scale = step / 3.;
    return {start, start + outgoing * scale, end - incoming * scale, end};
}

}
