/**
 * @file hermite.h
 * @brief Fits cubic spans using a fourth derivative error budget.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DEV_HERMITE_H
#define TS_SOLID_DEV_HERMITE_H

#include "solid/curve/linear-image.h"

#include <functional>
#include <limits>

namespace XOS::TS::Solid {

/**
 * @brief Bounds the relative rounding of Hermite control construction.
 */
inline constexpr double kHermiteRounding = 64. * std::numeric_limits<double>::epsilon();

/**
 * @brief Stores upper bounds for derivatives of orders one through four.
 */
using DerivativeRates = std::array<double, 4>;

/**
 * @brief Provides a bound over a parameter interval or requests subdivision.
 */
using SpanBound = std::function<std::optional<double>(double, double)>;

/**
 * @brief Bounds the fourth derivative of a composed curve.
 * @param curve Inner derivative bounds.
 * @param map Outer derivative bounds.
 * @return Upper bound with rounding allowance.
 */
[[nodiscard]] double HermiteFourth(
    const DerivativeRates& curve,
    const DerivativeRates& map) noexcept;

/**
 * @brief Bounds the pointwise cubic interpolation error.
 * @param step Parameter width.
 * @param fourth Fourth derivative bound.
 * @return Maximum error before control rounding.
 */
[[nodiscard]] double HermiteRemainder(double step, double fourth) noexcept;

/**
 * @brief Bisects an interval until all subintervals meet the target.
 * @param bound Error bound callback, returning no value to request a split.
 * @param span Increasing parameter interval.
 * @param tolerance Finite nonnegative tolerance.
 * @return Ordered endpoints or no value when certification exhausts the budget.
 */
[[nodiscard]] std::optional<std::vector<double>>
HermiteNodes(const SpanBound& bound, glm::dvec2 span, double tolerance);

/**
 * @brief Constructs Bezier controls from endpoint positions and native derivatives.
 * @param start First point.
 * @param outgoing Initial derivative.
 * @param end Final point.
 * @param incoming Final derivative.
 * @param step Parameter width.
 * @return Cubic control polygon.
 */
[[nodiscard]] PlanarCubic HermiteCubic(
    glm::dvec2 start,
    glm::dvec2 outgoing,
    glm::dvec2 end,
    glm::dvec2 incoming,
    double     step) noexcept;

}

#endif
