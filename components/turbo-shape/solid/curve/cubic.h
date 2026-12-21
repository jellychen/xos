/**
 * @file cubic.h
 * @brief Classifies and partitions spatial Bezier cubics for profile construction.
 * @details C++20 adaptation of SolidCore and NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_CUBIC_H
#define TS_SOLID_CURVE_CUBIC_H

#include "rebuild.h"

namespace XOS::TS::Solid {

/**
 * @brief Representation available to a profile builder.
 */
enum class CubicStanding {
    /**
     * @brief The control polygon lies within linear tolerance of the finite chord.
     */
    CHORD,
    /**
     * @brief Keep the cubic as a spline.
     */
    CURVE,
    /**
     * @brief No complete partition passed the selected checks.
     */
    REFUSED
};

/**
 * @brief One exact subcurve, retaining all four controls even for a chord.
 */
struct CubicPiece {
    /**
     * @brief Cartesian controls in increasing parameter order.
     */
    SpatialCubic points_;

    /**
     * @brief How to consume this piece.
     */
    CubicStanding standing_;
};

/**
 * @brief Bounds the distance to the finite chord using both interior controls.
 * @param cubic Finite Cartesian controls within the modeling range.
 * @return Maximum control distance in model units.
 */
[[nodiscard]] double CubicChordBound(const SpatialCubic& cubic) noexcept;

/**
 * @brief Tests one polynomial cubic with the pinned SMLib validity rules.
 * @param cubic Four controls with coordinate magnitudes at most 1e9.
 * @return Whole-curve verdict or no value for invalid coordinates.
 */
[[nodiscard]] std::optional<CubicStanding> ClassifyCubic(const SpatialCubic& cubic);

/**
 * @brief Splits rejected cubics at parameter midpoints in profile order.
 * @param cubic Four controls with coordinate magnitudes at most 1e9.
 * @return Ordered pieces, the single refused original on rollback or empty for invalid input.
 */
[[nodiscard]] std::vector<CubicPiece> CubicPieces(const SpatialCubic& cubic);

/**
 * @brief Applies additional endpoint and local radius checks before admitting spline edges.
 * @details This modeling policy can split curves accepted by SMLib. Radius searches are local.
 * @param cubic Four controls with coordinate magnitudes at most 1e9.
 * @return Ordered pieces, the single refused original on rollback or empty for invalid input.
 */
[[nodiscard]] std::vector<CubicPiece> CubicPiecesChecked(const SpatialCubic& cubic);

}

#endif
