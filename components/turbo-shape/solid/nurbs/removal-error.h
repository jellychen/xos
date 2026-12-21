/**
 * @file removal-error.h
 * @brief Shares homogeneous residuals and per-span costs for curve and surface removal.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_REMOVAL_ERROR_H
#define TS_SOLID_NURBS_REMOVAL_ERROR_H

#include "basis-extrema.h"

#include <algorithm>
#include <cmath>
#include <glm/vec4.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Combines two homogeneous points in component order, skipping the polynomial weight.
 * @param a Coefficient of the first point.
 * @param x First point.
 * @param y Second point.
 * @param polynomial Whether the input weights are implicitly one.
 * @return Weighted sum.
 */
inline glm::dvec4
MixRemoval(double a, const glm::dvec4& x, const glm::dvec4& y, bool polynomial) noexcept {
    auto h = a * x + (1. - a) * y;
    if (polynomial) {
        h.w = 1.;
    }
    return h;
}

/**
 * @brief Computes N_DistCptCptHomo without the polynomial sentinel.
 * @param h Difference of two controls.
 * @param polynomial Whether to omit the fourth component.
 * @return Native residual length.
 */
inline double RemovalResidual(const glm::dvec4& h, bool polynomial) noexcept {
    double d = h.x * h.x + h.y * h.y;
    d += h.z * h.z;
    if (!polynomial) {
        d += h.w * h.w;
    }
    return std::sqrt(d);
}

/**
 * @brief Computes the unscaled per-span error factors used by both global sweeps.
 * @param u Current working knots.
 * @param p Active degree.
 * @param r Last copy of the knot.
 * @param s Current multiplicity.
 * @param search Native convergence threshold.
 * @param weight Receives the center weight for a paired support.
 * @param failed Receives the last basis search status after native fallback.
 * @param maximum Receives factors beginning at the first affected span.
 * @return Number of active factors, including entries for empty spans.
 */
inline unsigned RemovalCosts(
    std::span<const double> u,
    unsigned                p,
    std::size_t             r,
    unsigned                s,
    double                  search,
    double&                 weight,
    bool&                   failed,
    std::array<double, 18>& maximum) noexcept {
    const auto   start = r - (p + s + 1) / 2;
    const bool   pair  = (p + s) % 2;
    BasisExtrema left, right;
    failed = !FindBasisExtrema(u, unsigned(start), p, search, left);
    if (pair) {
        const double a = (u[r] - u[start]) / (u[start + p + 1] - u[start]);
        const double b = (u[r] - u[start + 1]) / (u[start + p + 2] - u[start + 1]);
        weight         = a / (a + b);
        failed         = !FindBasisExtrema(u, unsigned(start + 1), p, search, right);
        const double x = weight * a, y = (1. - weight) * (1. - b);
        maximum[0] = x * left.high_[0];
        for (unsigned i = 1; i <= p; ++i) {
            maximum[i] = std::max(
                std::abs(x * left.high_[i] - y * right.low_[i - 1]),
                std::abs(y * right.high_[i - 1] - x * left.low_[i]));
        }
        maximum[p + 1] = y * right.high_[p];
    } else {
        std::copy_n(left.high_.begin(), p + 1, maximum.begin());
    }

    return p + 1 + unsigned(pair);
}

}

#endif
