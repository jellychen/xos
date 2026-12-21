/**
 * @file spiral.h
 * @brief Bounds the conical development of a rational UV curve.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DEV_SPIRAL_H
#define TS_SOLID_DEV_SPIRAL_H

#include "flatten.h"

namespace XOS::TS::Solid::Detail {

/**
 * @brief Bounds one cone image with ordered cubic pieces.
 * @param chart Neutral cone chart.
 * @param curve UV spline with positive weights.
 * @param target Absolute error budget.
 * @param output Destination replaced on success and cleared on failure.
 * @return Development result code.
 */
[[nodiscard]] DevelopError DevelopSpiral(
    const SheetChart&      chart,
    const Curve&           curve,
    double                 target,
    std::vector<FlatSpan>& output);

}

#endif
