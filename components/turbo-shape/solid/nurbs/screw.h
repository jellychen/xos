/**
 * @file screw.h
 * @brief Bounds angular lift error for rational quadratic screw spans.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_SCREW_H
#define TS_SOLID_NURBS_SCREW_H

#include <cmath>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Computes the worst angular discrepancy of the rational axial lift.
 * @param half Half angle of a span up to an eighth turn.
 * @return Maximum absolute angular error in radians.
 */
[[nodiscard]] inline double ScrewLiftError(double half) {
    /*
     * With s in [-1, 1], the angle is 2 atan(s tan(half/2)).
     * Equating its derivative to that of the rational lift gives the
     * unique positive stationary point. The error vanishes at both ends.
     */
    const auto tangent = std::tan(.5 * half);
    const auto sine    = std::sin(half);
    const auto q       = std::sqrt((half - sine) / (half + sine));
    const auto s       = q / tangent;
    return std::abs(half * s * (1. + tangent * tangent) / (1. + q * q) - 2. * std::atan(q));
}

}

#endif
