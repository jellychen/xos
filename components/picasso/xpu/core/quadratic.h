/**
 * @file quadratic.h
 * @brief Device-space polynomial evaluation and cubic subdivision limits.
 */

#ifndef XOS_PICASSO_XPU_CORE_QUADRATIC_H
#define XOS_PICASSO_XPU_CORE_QUADRATIC_H

#include "../../geometry/boolean/float-point.h"

#include <algorithm>
#include <cmath>

namespace XOS::Picasso::Xpu::Detail::Mesh {

using Picasso::Detail::Boolean::FloatPoint;

/**
 * @brief Maximum number of chords contributed by a single source curve.
 */
inline constexpr int kCurveLimit = 1024;

/**
 * @brief Form a midpoint without overflowing finite binary32 endpoints.
 * @param a First component.
 * @param b Second component.
 * @return Rounded average.
 */
inline float Midpoint(float a, float b) noexcept {
    return float((double(a) + b) * 0.5);
}

/**
 * @brief Evaluate the power basis at the point of greatest quadratic curvature.
 */
struct Quadratic {
    /**
     * @brief Quadratic coefficient from the second forward difference.
     */
    FloatPoint a_;

    /**
     * @brief Initial derivative.
     */
    FloatPoint b_;

    /**
     * @brief Source endpoint at zero.
     */
    FloatPoint c_;

    /**
     * @brief Subtract from the final endpoint first to preserve binary32 rounding.
     * @param p Three control points in traversal order.
     */
    explicit Quadratic(const FloatPoint* p)
        : a_(p[2] - 2 * p[1] + p[0]), b_(2 * (p[1] - p[0])), c_(p[0]) {
    }

    /**
     * @brief Evaluate the quadratic by Horner's rule.
     * @param t Curve parameter, including extrapolated flatness probes.
     * @return Position in device pixels.
     */
    FloatPoint Eval(float t) const noexcept {
        return (a_ * t + b_) * t + c_;
    }
};

/**
 * @brief Bound cubic subdivision depth with Wang's fourth-power estimate.
 * @param p Four control points in traversal order.
 * @param tolerance Positive device-space error budget.
 * @return Power-of-two chord budget for recursive bisection.
 */
inline int CubicPointCount(const FloatPoint* p, float tolerance) noexcept {
    const auto  a         = p[0] - 2 * p[1] + p[2];
    const auto  b         = p[1] - 2 * p[2] + p[3];
    const float precision = 1.0f / tolerance;
    float       power     = std::max(a.Dot(a), b.Dot(b)) * (0.5625f * (precision * precision));
    int         count     = 1;
    /*
     * Each bisection divides the fourth power of the estimate by sixteen.
     */
    while (power > 1 && count < kCurveLimit) {
        power *= 0.0625f;
        count *= 2;
    }
    return count;
}

}

#endif
