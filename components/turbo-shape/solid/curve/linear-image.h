/**
 * @file linear-image.h
 * @brief Bounds the complete scalar image of collinear positive-weight splines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_LINEAR_IMAGE_H
#define TS_SOLID_CURVE_LINEAR_IMAGE_H

#include "fit.h"

#include <variant>

namespace XOS::TS::Solid {

/**
 * @brief Endpoints of a complete linear extent in sketch coordinates.
 */
using PlanarLine = std::array<glm::dvec2, 2>;

/**
 * @brief A non-linear image or the extent of a linear one, including a repeated point.
 */
using LinearExtent = std::variant<std::monostate, PlanarLine>;

/**
 * @brief Classifies an exact projected net and encloses the extrema even when the curve doubles
 * back.
 * @param points Ordered planar controls.
 * @param degree Spline degree from one to nine.
 * @param knots Full clamped knots.
 * @param weights Positive weights or empty for polynomial controls.
 * @param roundoff Finite nonnegative allowance for projection roundoff.
 * @return Monostate for a planar image, endpoints for a line or point, or no value on failure.
 */
[[nodiscard]] std::optional<LinearExtent> LinearImage(
    std::span<const glm::dvec2> points,
    unsigned                    degree,
    std::span<const double>     knots,
    std::span<const double>     weights,
    double                      roundoff);

}

#endif
