/**
 * @file band-lu.h
 * @brief Shares packed band elimination and division checks with spline interpolation.
 * @details C++20 adaptation of NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_BAND_LU_H
#define TS_SOLID_NURBS_BAND_LU_H

#include <cmath>
#include <limits>
#include <span>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Applies the division branch of N_FloatOpIsBad with range checks enabled.
 * @param numerator Finite dividend.
 * @param denominator Finite divisor.
 * @return True if the reference routine permits the division.
 */
[[nodiscard]] inline bool SafeQuotient(double numerator, double denominator) noexcept {
    if (denominator == 0.) {
        return false;
    }
    if (numerator == 0.) {
        return true;
    }
    const double x = std::abs(numerator), y = std::abs(denominator);
    return (y <= 1. && x < std::numeric_limits<double>::max() * y) ||
           (y >= 1. && x > std::numeric_limits<double>::min() * y);
}

/**
 * @brief Factors an unscaled square matrix using the SMLib banded LU order.
 * @param rows Mutable packed matrix with the main diagonal at offset band.
 * @param band Number of diagonals on each side.
 * @return False for invalid storage or a small pivot needed during elimination.
 */
[[nodiscard]] bool FactorBand(std::span<double> rows, std::size_t band) noexcept;

}

#endif
