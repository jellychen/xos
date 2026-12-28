/**
 * @file recognition.h
 * @brief Queries a spline with the analytic recognition and edge evaluation rules.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore edge queries. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_RECOGNITION_H
#define TS_SOLID_CURVE_RECOGNITION_H

#include "curve.h"
#include "spatial-arc.h"

namespace XOS::TS::Solid {
namespace Detail {

/**
 * @brief Tests an isocurve at the tolerance of its parent surface.
 * @param curve Clamped rational quadratic.
 * @param tolerance Absolute spatial tolerance in model units.
 * @param degrees Original sweep before conversion to radians.
 * @return Circle frame and arc or no value if the samples fail.
 */
[[nodiscard]] std::optional<SpatialArc>
CircleAtTolerance(const Curve& curve, double tolerance, double& degrees) noexcept;

}

/**
 * @brief Tests a clamped rational quadratic with the SMLib five-point circle test.
 * @details This is a sampled classification. Keep the original spline for exact evaluation.
 * @param curve Clamped spline with positive weights.
 * @param scale Nonnegative multiplier for the coordinate-scaled distance tolerance.
 * @return Oriented arc in radians or no value if the test fails.
 */
[[nodiscard]] std::optional<SpatialArc> RecognizeCircle(
    const Curve& curve,
    double       scale = 1.) noexcept;

/**
 * @brief Evaluates the unit tangent using the SmApiEdgeTangent span and length rules.
 * @param curve Retained edge spline.
 * @param t Native edge parameter in the active interval.
 * @return Increasing unit tangent or no value for invalid or singular input.
 */
[[nodiscard]] std::optional<glm::dvec3> EdgeTangent(const Curve& curve, double t) noexcept;

}

#endif
