/**
 * @file spline-projection.h
 * @brief Bounded spline search with the caller's spatial tolerance.
 */

#ifndef TS_SOLID_CURVE_SPLINE_PROJECTION_H
#define TS_SOLID_CURVE_SPLINE_PROJECTION_H

#include "closest.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Evaluates a local minimum with unweighted basis recurrences.
 * @param curve Polynomial spline with unit weights.
 * @param target Query point.
 * @param seed Initial guess.
 * @param range Leaf domain.
 * @return Valid local minimum or no value on failure.
 */
[[nodiscard]] std::optional<XOS::TS::Solid::CurvePoint> LocalPolynomialPoint(
    const Curve& curve,glm::dvec3 target,double seed,glm::dvec2 range) noexcept;

/**
 * @brief Searches regular spline spans in native decomposition order.
 * @param curve Polynomial spline with unit weights.
 * @param target Spatial query point.
 * @param tolerance Distance band retained around the closest solution.
 * @param candidates Optional ordered list of distinct point solutions, cleared on entry.
 * @return Search status and first solution in distance and parameter order.
 */
[[nodiscard]] CurveProjection ProjectPolynomialPoint(
    const Curve& curve, glm::dvec3 target, double tolerance,
    std::vector<XOS::TS::Solid::CurvePoint>* candidates = nullptr);

}

#endif
