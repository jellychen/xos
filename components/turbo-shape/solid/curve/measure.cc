/**
 * @file measure.cc
 * @brief Measures native arc length and resolves distance samples across spline knots.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib and SolidCore geometry. See
 * solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "measure.h"

#include "solid/datum/points.h"
#include "solid/nurbs/homogeneous.h"
#include "solid/nurbs/quadrature.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <numeric>

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Integrates a smooth speed with a shared work budget and embedded error test.
 * @param speed Scalar speed function.
 * @param a Lower parameter.
 * @param b Upper parameter.
 * @param work Remaining panels.
 * @param depth Current recursion depth.
 * @return Integrated length or a negative failure sentinel.
 */
double
Panel(const auto& speed, double a, double b, std::size_t& work, unsigned depth = 0) noexcept {
    if (!work || !(a < b)) {
        return -1.;
    }
    --work;
    const double mid = std::midpoint(a, b), half = (b - a) * .5;
    double       high = 0., low = 0.;
    for (unsigned i = 0; i < 8; ++i) {
        const auto   x     = half * Detail::Quadrature::kNodes[i];
        const double value = i ? speed(mid - x) + speed(mid + x) : speed(mid);
        if (!(value >= 0. && std::isfinite(value))) {
            return -1.;
        }
        high += Detail::Quadrature::kKronrod[i] * value;
        low += Detail::Quadrature::kGauss[i] * value;
    }
    if (std::abs(high - low) * half <= 2.e-12 * (high * half + 1.e-4)) {
        return high * half;
    }
    if (depth == 40 || mid == a || mid == b) {
        return -1.;
    }
    const double left  = Panel(speed, a, mid, work, depth + 1);
    const double right = Panel(speed, mid, b, work, depth + 1);
    return left >= 0. && right >= 0. ? left + right : -1.;
}

}

/**
 * @brief Evaluates a clamped distance when the total length is already known.
 * @param curve Positive-weight native curve.
 * @param range Measurement limits.
 * @param length Total measured length.
 * @param distance Nonnegative distance.
 * @param fromEnd Measure from the upper limit.
 * @return Sample with increasing-parameter tangent or no solution.
 */
std::optional<CurveSample> Detail::LocateOnCurve(
    const Curve& curve,
    glm::dvec2   range,
    double       length,
    double       distance,
    bool         fromEnd) noexcept {
    const double start  = fromEnd ? range.y : range.x;
    const auto   result = FindParameterAtArcLength(curve, start, fromEnd ? -distance : distance);
    if (!result) {
        return {};
    }

    /*
     * A full-domain call preserves the solver's own past-end flag.
     * Trimmed intervals additionally enforce the caller's bounds.
     */
    const bool   trimmed = range != curve.Space().Range();
    const bool   past    = trimmed ? distance > length : result->second;
    const double t       = trimmed && past ? (fromEnd ? range.x : range.y)
                                           : std::clamp(result->first, range.x, range.y);
    const auto   jet     = curve.Jet(t, 1, !fromEnd);
    if (!jet) {
        return {};
    }
    const double              squared = glm::dot((*jet)[1], (*jet)[1]);
    std::optional<glm::dvec3> tangent;
    if (squared >= 1.e-24) {
        tangent = (*jet)[1] / std::sqrt(squared);
    }
    return CurveSample{t, (*jet)[0], tangent, past};
}

/**
 * @brief Locates a point by physical distance and clamps overshoot to the far end.
 * @param curve Spatial spline borrowed for this call.
 * @param distance Finite nonnegative length in model units.
 * @param fromEnd Measure from the upper limit. At a knot use the span starting there.
 * @param range Optional ordered limits within the native domain.
 * @return Native sample or no value on invalid input or failed inversion.
 */
std::optional<CurveSample> PointAtArcLength(
    const Curve&              curve,
    double                    distance,
    bool                      fromEnd,
    std::optional<glm::dvec2> range) noexcept {
    if (!(distance >= 0. && std::isfinite(distance))) {
        return {};
    }
    /*
     * The original solver measures only the spans it visits. An explicit
     * trim also needs its total length for the public clamping contract.
     */
    const auto domain = curve.Space().Range();
    if (range.value_or(domain) == domain) {
        return Detail::LocateOnCurve(curve, domain, 0., distance, fromEnd);
    }
    const auto length = ArcLength(curve, range);
    if (!length) {
        return {};
    }
    return Detail::LocateOnCurve(
        curve, range.value_or(curve.Space().Range()), *length, distance, fromEnd);
}

/**
 * @brief Finds the point halfway along a nonzero measured interval.
 * @param curve Spatial spline borrowed for this call.
 * @param range Optional ordered limits within the native domain.
 * @param accuracy Positive integration budget for the total length.
 * @return Total length and midpoint when both exist.
 */
std::optional<std::pair<double, glm::dvec3>>
LengthAndMidpoint(const Curve& curve, std::optional<glm::dvec2> range, double accuracy) noexcept {
    const auto length = ArcLength(curve, range, accuracy);
    if (!length || !(*length > 0.)) {
        return {};
    }
    const auto limits    = range.value_or(curve.Space().Range());
    const auto parameter = FindParameterAtArcLength(curve, limits.x, *length * .5);
    if (!parameter) {
        return {};
    }
    const auto point = curve.Point(std::clamp(parameter->first, limits.x, limits.y));
    if (!point) {
        return {};
    }
    return std::pair{*length, *point};
}

/**
 * @brief Integrates one quadrant of a complete planar ellipse.
 * @param center Ellipse center.
 * @param majorEnd Point at the end of the first radius.
 * @param normal Nonzero direction perpendicular to the first axis.
 * @param minorRadius Positive second radius.
 * @return Perimeter or no value for invalid axes or unresolved integration.
 */
std::optional<double> EllipseLengthInPlane(
    glm::dvec3 center,
    glm::dvec3 majorEnd,
    glm::dvec3 normal,
    double     minorRadius) noexcept {
    const auto n = UnitDirection(normal), x = UnitDirection(majorEnd - center);
    if (!n || !x || std::abs(glm::dot(*n, *x)) > 1.e-10 || !(minorRadius > 0.)) {
        return {};
    }
    const auto   major   = glm::distance(center, majorEnd);
    std::size_t  work    = 65536;
    const double quarter = Panel(
        [&](double t) { return std::hypot(major * std::sin(t), minorRadius * std::cos(t)); },
        0.,
        std::numbers::pi * .5,
        work);
    if (!(quarter > 0. && std::isfinite(4. * quarter))) {
        return {};
    }
    return 4. * quarter;
}

/**
 * @brief Computes the unit tangent and the Frenet curvature vector.
 * @param curve Spatial spline borrowed for this call.
 * @param t Native parameter.
 * @param left Use the incoming derivative at an interior knot.
 * @return Unit tangent and curvature vector or no value at singular points.
 */
std::optional<std::pair<glm::dvec3, glm::dvec3>>
TangentAndCurvature(const Curve& curve, double t, bool left) noexcept {
    const auto jet = curve.Jet(t, 2, left);
    if (!jet) {
        return {};
    }
    const auto   v = (*jet)[1], a = (*jet)[2];
    const double squared = glm::dot(v, v);
    if (squared < 1.e-24 || !std::isfinite(squared)) {
        return {};
    }
    const auto k = glm::cross(glm::cross(v, a), v) / (squared * squared);
    if (!Detail::Finite(k)) {
        return {};
    }
    return std::pair{v / std::sqrt(squared), k};
}

/**
 * @brief Samples native positions in input order.
 * @param curve Spatial spline borrowed for this call.
 * @param parameters Borrowed native coordinates.
 * @return Owned array with empty entries at invalid parameters.
 */
std::vector<std::optional<glm::dvec3>> CurvePoints(
    const Curve&            curve,
    std::span<const double> parameters) {
    std::vector<std::optional<glm::dvec3>> points;
    points.reserve(parameters.size());
    for (double t : parameters) {
        points.push_back(curve.Point(t));
    }
    return points;
}

}
