/**
 * @file basis-extrema.h
 * @brief Bounds a single basis function on its active spans for spline editing.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_BASIS_EXTREMA_H
#define TS_SOLID_NURBS_BASIS_EXTREMA_H

#include <array>
#include <span>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Holds the per-span extrema of one basis function through degree sixteen.
 */
struct BasisExtrema {
    /**
     * @brief Lower and upper values in support order, including repeated knots.
     */
    std::array<double, 17> low_, high_;
};

/**
 * @brief Computes the native peak used by a single knot removal.
 * @param knots Full working knot vector including endpoint copies.
 * @param index Zero-based basis index.
 * @param degree Source degree through sixteen.
 * @param tolerance First derivative and peak convergence threshold.
 * @param failed Optional output for the native search failure before fallback.
 * @return Maximum value or the reference fallback of one on a failed search.
 */
[[nodiscard]] double BasisMaximum(
    std::span<const double> knots,
    unsigned                index,
    unsigned                degree,
    double                  tolerance,
    bool*                   failed = nullptr) noexcept;

/**
 * @brief Follows N_BasisFindAllSpanMaxima on a local knot sequence from knot removal.
 * @param knots Clamped working sequence, with both ends repeated at least degree plus one times.
 * @param index Zero-based basis index.
 * @param degree Source degree from one through sixteen.
 * @param tolerance First derivative and peak convergence threshold.
 * @param result Receives the span extrema or the unit interval fallback.
 * @return False when the search fails to converge.
 */
[[nodiscard]] bool FindBasisExtrema(
    std::span<const double> knots,
    unsigned                index,
    unsigned                degree,
    double                  tolerance,
    BasisExtrema&           result) noexcept;

}

#endif
