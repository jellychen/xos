/**
 * @file local-point.cc
 * @brief Evaluates bounded spatial curve projections and local extrema.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#if defined(__clang__)
#pragma clang fp contract(off)
#endif

#include "closest.h"

#include "local-extremum.h"
#include "curve-values.h"
#include "spline-projection.h"
#include "solid/nurbs/homogeneous.h"

namespace XOS::TS::Solid {

namespace {

/**
 * @brief Returns the largest absolute coordinate for the SMLib scale test.
 * @param p Euclidean point.
 * @return Nonnegative scale in model units.
 */
double CoordinateScale(glm::dvec3 p) noexcept {
    return std::max({std::abs(p.x), std::abs(p.y), std::abs(p.z)});
}

/**
 * @brief Tests whether the entire control box is point sized, as in sm_IsNCrvDegenerate.
 * @param curve Spatial curve borrowed for the singularity check.
 * @return True when all three control box extents are within scaled zero.
 */
bool IsPointSized(const Curve& curve) noexcept {
    const auto poles = curve.Controls();
    auto       low = glm::dvec3(poles.front()) / poles.front().w, high = low;
    for (const auto& h : poles.subspan(1)) {
        const auto p = glm::dvec3(h) / h.w;
        low          = glm::min(low, p);
        high         = glm::max(high, p);
    }
    const double tolerance = 1.e-12 * (1. + std::max(CoordinateScale(low), CoordinateScale(high)));
    return CoordinateScale(high - low) <= tolerance;
}

/**
 * @brief Resolves one bounded SmCurve local operation with nonzero tangent evaluation.
 * @param curve Continuous spline borrowed for this call.
 * @param target Cartesian test point in model units.
 * @param seed Initial native parameter, clamped to the search interval.
 * @param mode Requested local operation.
 * @param range Optional subinterval of the native domain.
 * @return Parameter, position and distance or no value on failure.
 */
template<bool Rational>
std::optional<CurvePoint> LocalPoint(
    const Curve&              curve,
    glm::dvec3                target,
    double                    seed,
    CurveExtremumMode         mode,
    std::optional<glm::dvec2> range) noexcept {
    const auto domain = curve.Space().Range(), bounds = range.value_or(domain);
    if (!Detail::Finite(target) || !std::isfinite(seed) ||
        !(domain.x <= bounds.x && bounds.x <= bounds.y && bounds.y <= domain.y)) {
        return {};
    }
    const auto evaluate = [&](double t, bool left) -> std::optional<std::array<glm::dvec3, 3>> {
        const auto row = Detail::CurveDerivatives<glm::dvec3>(curve.Space(),curve.Controls(),t,2,left,Rational);
        if (!row) {
            return {};
        }
        const auto& p       = (*row)[0];
        auto        tangent = (*row)[1];
        const auto& second  = (*row)[2];
        /*
         * SmBSplineCurve::Evaluate requests a nonzero tangent for point solves.
         * Reversal depends on the full curve midpoint, not the local interval.
         */
        const double length = 1.1 * (1.e-12 * (1. + CoordinateScale(p)));
        if (glm::dot(tangent, tangent) < length * length) {
            const double acceleration = glm::length(second);
            if (acceleration > length) {
                tangent = (length / acceleration) * second;
                if (t > (domain.x + domain.y) / 2.) {
                    tangent *= -1.;
                }
            }
        }
        return std::array{p, tangent, second};
    };
    const auto singular = [&] { return IsPointSized(curve); };
    const auto t = Detail::CurveExtremum(bounds, target, mode, evaluate, singular).Solve(seed);
    if (!t) {
        return {};
    }
    const auto p = Detail::CurvePoint<glm::dvec3>(curve.Space(),curve.Controls(),*t,false,Rational);
    if (!p) {
        return {};
    }
    const double distance = glm::distance(*p, target);
    if (!std::isfinite(distance)) {
        return {};
    }
    return CurvePoint{*p, *t, distance};
}
}

std::optional<CurvePoint> LocalCurvePoint(const Curve& curve,glm::dvec3 target,double seed,
    CurveExtremumMode mode,std::optional<glm::dvec2> range) noexcept {
    return LocalPoint<true>(curve,target,seed,mode,range);
}

std::optional<CurvePoint> Detail::LocalPolynomialPoint(const Curve& curve,glm::dvec3 target,
    double seed,glm::dvec2 range) noexcept {
    return LocalPoint<false>(curve,target,seed,CurveExtremumMode::Minimum,range);
}

}
