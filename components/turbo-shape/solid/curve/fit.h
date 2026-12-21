/**
 * @file fit.h
 * @brief Fits open and cyclic planar samples to bounded cubic splines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_FIT_H
#define TS_SOLID_CURVE_FIT_H

#include "uv-spline.h"

#include <utility>
#include <glm/vec4.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Holds one planar cubic in the basis specified by the producing function.
 */
using PlanarCubic = std::array<glm::dvec2, 4>;

/**
 * @brief Checks explicit clamped fit metadata without allocating a spline.
 * @param count Number of input controls.
 * @param degree Degree from one through nine.
 * @param knots Full knot vector.
 * @param weights Empty for polynomial controls.
 * @param limit Maximum permitted controls, at most 16384.
 * @return True for a bounded continuous polynomial or positive-weight rational spline.
 */
[[nodiscard]] bool CheckControl(
    std::size_t             count,
    unsigned                degree,
    std::span<const double> knots,
    std::span<const double> weights,
    std::size_t             limit = 16384) noexcept;

/**
 * @brief Lifts planar controls to normalized homogeneous spatial poles.
 * @param points Finite planar controls.
 * @param weights Positive matching weights or an empty span.
 * @return Owned controls or no value for invalid weights or coordinates.
 */
[[nodiscard]] std::optional<std::vector<glm::dvec4>> HomogeneousControls(
    std::span<const glm::dvec2> points,
    std::span<const double>     weights);

/**
 * @brief Reverses weights and reflects knots across the full outer interval.
 * @param knots Original knots.
 * @param weights Original weights or an empty span.
 * @return Raw reversed knots and weights, including unrepresentable knot results.
 */
[[nodiscard]] std::pair<std::vector<double>, std::vector<double>> ReversedMetadata(
    std::span<const double> knots,
    std::span<const double> weights);

/**
 * @brief Checks exact closure and three distinct samples with regular chords.
 * @param points Cyclic sequence including its repeated endpoint.
 * @return True for a usable bounded periodic sequence.
 */
[[nodiscard]] bool CheckPeriodic(std::span<const glm::dvec2> points) noexcept;

/**
 * @brief Interpolates an open sequence with natural endpoint conditions.
 * @param points Finite ordered fit samples.
 * @return Hermite tuples of start, end and both local tangents, empty optional on failure.
 */
[[nodiscard]] std::optional<std::vector<PlanarCubic>> NaturalSpans(
    std::span<const glm::dvec2> points);

/**
 * @brief Builds cubic Bezier spans from a shared chord-length solve.
 * @param points Ordered fit samples.
 * @param periodic Require repeated endpoints and cyclic second derivatives.
 * @return Four controls per span or no value on failure.
 */
[[nodiscard]] std::optional<std::vector<PlanarCubic>> FitBeziers(
    std::span<const glm::dvec2> points,
    bool                        periodic = false);

/**
 * @brief Converts fit points into clamped splines with a per-entity budget.
 * @param points At least two fit samples.
 * @param periodic Use cyclic endpoint conditions.
 * @param limit Control budget from four through 16384 per output curve.
 * @return Owned curves in path order or no value for an invalid fit.
 */
[[nodiscard]] std::optional<std::vector<UVSpline>>
FitSplines(std::span<const glm::dvec2> points, bool periodic = false, std::size_t limit = 16384);

}

#endif
