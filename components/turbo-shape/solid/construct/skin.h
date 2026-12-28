/**
 * @file skin.h
 * @brief Interpolates projective section rows in a single banded solve.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_SKIN_H
#define TS_SOLID_CONSTRUCT_SKIN_H

#include "solid/curve/curve.h"

#include <glm/vec4.hpp>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Elevates and refines section polygons into a shared spline space.
 * @param sections Ordered clamped curves.
 * @param grid Empty storage for the section-major grid. Discard on failure.
 * @return Common transverse basis or no value for incompatible data.
 */
[[nodiscard]] std::optional<Basis> PrepareSkinGrid(
    std::span<const Curve>   sections,
    std::vector<glm::dvec4>& grid);

/**
 * @brief Converts a nearly constant weight row to polynomial controls before fitting.
 * @param row One nonempty positive-weight section in homogeneous coordinates.
 * @param rational Set on encountering nonconstant weights.
 * @return False for invalid coordinates or weights outside the rational fit interval.
 */
[[nodiscard]] bool PrepareSkinRow(std::span<glm::dvec4> row, bool& rational);

/**
 * @brief Inserts all missing knots right to left, directly into one skin row.
 * @param poles Source controls in projective coordinates.
 * @param old Source knots after domain alignment.
 * @param add Sorted interior knots missing from the source.
 * @param basis Clamped target basis obtained by merging old and add.
 * @param out Destination row with one slot per target control.
 * @return False for incompatible dimensions, weights or a collapsed denominator.
 */
[[nodiscard]] bool RefineSkinRow(
    std::span<const glm::dvec4> poles,
    std::span<const double>     old,
    std::span<const double>     add,
    const Basis&                basis,
    std::span<glm::dvec4>       out);

/**
 * @brief Fits the section direction of a skin using averaged column chord parameters.
 * @param rows Section-major homogeneous coordinates, replaced by spline controls on success.
 * @param count Number of sections with the same nonzero row width.
 * @param degree Requested degree, one through three, lowered for short sequences.
 * @param parameters Strictly increasing parameters from zero to one, empty for chord lengths.
 * @return Interpolating basis or no value when the row system cannot be certified.
 */
[[nodiscard]] std::optional<Basis> FitSkin(
    std::span<glm::dvec4>   rows,
    unsigned                count,
    unsigned                degree,
    std::span<const double> parameters = {});

}

#endif
