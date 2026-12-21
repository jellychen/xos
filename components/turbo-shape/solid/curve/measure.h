/**
 * @file measure.h
 * @brief Measures native arc length and resolves distance samples across spline knots.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib and SolidCore geometry. See
 * solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_MEASURE_H
#define TS_SOLID_CURVE_MEASURE_H

#include "curve.h"

namespace XOS::TS::Solid {

/**
 * @brief Stores a distance sample, retaining the original parameter and direction.
 */
struct CurveSample {
    /**
     * @brief Native spline parameter after clamping.
     */
    double parameter_;
    /**
     * @brief Point in model units.
     */
    glm::dvec3 point_;
    /**
     * @brief Increasing unit tangent when speed is nonzero.
     */
    std::optional<glm::dvec3> tangent_;
    /**
     * @brief SMLib past-end flag on a full curve or explicit overshoot of a trimmed range.
     */
    bool past_end_;
};

/**
 * @brief Integrates speed on the SmCurve cache leaves of a continuous positive-weight spline.
 * @param curve Spatial spline borrowed for this call.
 * @param range Optional ordered limits within the native domain.
 * @param accuracy Positive relative integration budget divided among leaves.
 * @return Length or no value for invalid input. An ODE failure contributes zero as in SMLib.
 */
[[nodiscard]] std::optional<double> ArcLength(
    const Curve&              curve,
    std::optional<glm::dvec2> range    = {},
    double                    accuracy = 1.e-10) noexcept;

/**
 * @brief Walks native knots from an arbitrary start using the signed SmCurve distance convention.
 * @warning The original Newton iteration may return an endpoint for an interior distance.
 * Check the physical residual separately before using a sample to edit topology.
 * @param curve Spatial spline borrowed for this call.
 * @param start Native start parameter.
 * @param distance Signed displacement in model units.
 * @return End parameter and past-end flag, or no value on invalid input or stalled iteration.
 */
[[nodiscard]] std::optional<std::pair<double, bool>>
FindParameterAtArcLength(const Curve& curve, double start, double distance) noexcept;

/**
 * @brief Locates a point by physical distance and clamps overshoot to the far end.
 * @param curve Spatial spline borrowed for this call.
 * @param distance Finite nonnegative length in model units.
 * @param fromEnd Measure from the upper limit. At a knot use the span starting there.
 * @param range Optional ordered limits within the native domain.
 * @return Native sample or no value on invalid input or failed inversion.
 */
[[nodiscard]] std::optional<CurveSample> PointAtArcLength(
    const Curve&              curve,
    double                    distance,
    bool                      fromEnd = false,
    std::optional<glm::dvec2> range   = {}) noexcept;

/**
 * @brief Finds the point halfway along a nonzero measured interval.
 * @param curve Spatial spline borrowed for this call.
 * @param range Optional ordered limits within the native domain.
 * @param accuracy Positive integration budget for the total length.
 * @return Total length and midpoint when both exist.
 */
[[nodiscard]] std::optional<std::pair<double, glm::dvec3>> LengthAndMidpoint(
    const Curve&              curve,
    std::optional<glm::dvec2> range    = {},
    double                    accuracy = 1.e-10) noexcept;

/**
 * @brief Integrates one quadrant of a complete planar ellipse.
 * @param center Ellipse center.
 * @param majorEnd Point at the end of the first radius.
 * @param normal Nonzero direction perpendicular to the first axis.
 * @param minorRadius Positive second radius.
 * @return Perimeter or no value for invalid axes or unresolved integration.
 */
[[nodiscard]] std::optional<double> EllipseLengthInPlane(
    glm::dvec3 center,
    glm::dvec3 majorEnd,
    glm::dvec3 normal,
    double     minorRadius) noexcept;

/**
 * @brief Computes the unit tangent and the Frenet curvature vector.
 * @param curve Spatial spline borrowed for this call.
 * @param t Native parameter.
 * @param left Use the incoming derivative at an interior knot.
 * @return Unit tangent and curvature vector or no value at singular points.
 */
[[nodiscard]] std::optional<std::pair<glm::dvec3, glm::dvec3>>
TangentAndCurvature(const Curve& curve, double t, bool left = false) noexcept;

/**
 * @brief Samples native positions in input order.
 * @param curve Spatial spline borrowed for this call.
 * @param parameters Borrowed native coordinates.
 * @return Owned array with empty entries at invalid parameters.
 */
[[nodiscard]] std::vector<std::optional<glm::dvec3>> CurvePoints(
    const Curve&            curve,
    std::span<const double> parameters);

namespace Detail {

/**
 * @brief Reuses an already measured interval to resolve one physical distance.
 * @param curve Borrowed curve used for the length measurement.
 * @param range Measured native range.
 * @param length Previously computed arc length.
 * @param distance Nonnegative requested distance.
 * @param fromEnd Measure from the end.
 * @return Clamped sample or no value for an unresolved parameter.
 */
[[nodiscard]] std::optional<CurveSample> LocateOnCurve(
    const Curve& curve,
    glm::dvec2   range,
    double       length,
    double       distance,
    bool         fromEnd) noexcept;
}
}

#endif
