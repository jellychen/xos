/**
 * @file span-gap.h
 * @brief Bounds the spatial gap of reparameterized B-splines by their common Bernstein nets.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CURVE_SPAN_GAP_H
#define TS_SOLID_CURVE_SPAN_GAP_H

#include "parameter-map.h"

#include <span>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Rounds a finite-dimensional floating-point error scale upwards.
 * @param operations Number of rounded arithmetic operations.
 * @return Accumulation factor using half the double precision epsilon.
 */
[[nodiscard]] inline double Gamma(std::size_t operations) noexcept {
    const double cumulative = double(operations) * 0x1p-53;
    return cumulative / (1. - cumulative);
}

/**
 * @brief Compares two piecewise polynomial or rational curves after lifting the parameter map.
 * @param edge Increasing Bezier spans of the spatial curve.
 * @param iso Increasing Bezier spans of the support boundary.
 * @param nodes Edge-to-boundary correspondence, with no boundary knot inside a segment.
 * @param rational Compare the full homogeneous lifts when either curve has non-unit weights.
 * @return Conservative distance or infinity on invalid or ill-conditioned data.
 */
[[nodiscard]] double SpanGap(
    std::span<const Curve>      edge,
    std::span<const Curve>      iso,
    std::span<const glm::dvec2> nodes,
    bool                        rational = false) noexcept;
}

}

#endif
