/**
 * @file variable-knots.h
 * @brief Matches cubic skin rows without snapping their interpolation parameters.
 * @details Adapted from N_MergeKnotVectors in SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_BLEND_VARIABLE_KNOTS_H
#define TS_SOLID_BLEND_VARIABLE_KNOTS_H

#include <span>
#include <vector>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Computes separate insertions for an interpolated row and its Hermite boundary.
 * @details Inputs are validated cubic bases. The two scratch lists must be distinct and
 * must not overlap the input spans. Discard their contents on failure.
 * @param inside Clamped cubic interpolation knots.
 * @param rail Clamped cubic contact knots over the same interval.
 * @param inner Knots to insert in the interpolation row.
 * @param outer Knots to insert in the boundary row.
 * @return False for incompatible intervals or an ambiguous endpoint match.
 */
[[nodiscard]] bool VariableInsertions(
    std::span<const double> inside,
    std::span<const double> rail,
    std::vector<double>&    inner,
    std::vector<double>&    outer);

}

#endif
