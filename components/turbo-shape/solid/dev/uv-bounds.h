/**
 * @file uv-bounds.h
 * @brief Encloses native derivatives of a rational parameter curve.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DEV_UV_BOUNDS_H
#define TS_SOLID_DEV_UV_BOUNDS_H

#include "solid/curve/curve.h"
#include "solid/curve/rim-interval.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Stores both components from position through the fourth derivative.
 */
using UVBounds = std::array<std::array<RimInterval, 2>, 5>;

/**
 * @brief Encloses the Cartesian derivatives on a single nonempty knot span.
 * @param curve Homogeneous parameter curve.
 * @param cell Knot span index.
 * @param range Closed subinterval.
 * @param order Last requested derivative up to four.
 * @return Bounds or no value when subdivision is needed.
 */
[[nodiscard]] std::optional<UVBounds>
EncloseUV(const Curve& curve, std::size_t cell, RimInterval range, unsigned order) noexcept;

}

#endif
