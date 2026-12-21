/**
 * @file trim-gap.h
 * @brief Bounds a fitted UV edge against a positive rational tensor surface.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_TRIM_GAP_H
#define TS_SOLID_SURFACE_TRIM_GAP_H

#include "surface.h"
#include "trim-curve.h"

namespace XOS::TS::Solid {

/**
 * @brief Checks the complete fit using speed and acceleration bounds on both spatial paths.
 * @details Requires clamped, continuous, positive-weight splines and exact closure
 * where a periodic seam is crossed. Never changes the fit or the input tolerance.
 * @param surface Tensor support used for the fit, in the same parameterization.
 * @param edge Spatial reference curve.
 * @param trim Fitted UV path in increasing edge order.
 * @param tolerance Requested maximum distance in model units.
 * @return Conservative upper gap, or no value for unsupported, over-budget or unresolved inputs.
 */
[[nodiscard]] std::optional<double> BoundTrimGap(
    const Surface&   surface,
    const Curve&     edge,
    const TrimCurve& trim,
    double           tolerance) noexcept;

}

#endif
