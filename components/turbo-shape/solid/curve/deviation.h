/**
 * @file deviation.h
 * @brief Bounds corresponding points of two clamped polynomial splines.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_DEVIATION_H
#define TS_SOLID_CURVE_DEVIATION_H

#include "curve.h"
#include "uv-spline.h"

namespace XOS::TS::Solid {

/**
 * @brief Bounds spatial separation at every shared native parameter using control hulls.
 * @param a First clamped unit-weight curve.
 * @param b Second clamped unit-weight curve on the same domain.
 * @param worst Optional output interval with the largest control gap.
 * @return An upper bound, or no value for incompatible, rational or unsupported input.
 */
[[nodiscard]] std::optional<double>
CurveDistance(const Curve& a, const Curve& b, glm::dvec2* worst = nullptr) noexcept;

/**
 * @brief Bounds planar separation over the common parameter domain.
 * @param a First clamped unit-weight spline.
 * @param b Second clamped unit-weight spline.
 * @return An upper bound or no value on incompatible input or overflow.
 */
[[nodiscard]] std::optional<double> SplineDistanceBound(
    const UVSpline& a,
    const UVSpline& b) noexcept;

}

#endif
