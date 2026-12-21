/**
 * @file flatten.h
 * @brief Develops UV curves without changing their traversal order.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_DEV_FLATTEN_H
#define TS_SOLID_DEV_FLATTEN_H

#include "chart.h"

#include "solid/curve/segment.h"

namespace XOS::TS::Solid {

/**
 * @brief Holds a cubic approximation and its absolute error budget over native parameters.
 */
struct FlatSpan {
    glm::dvec2  range_;
    PlanarCubic controls_;
    double      bound_;
};

/**
 * @brief Records an exact segment, a linearly transformed spline or a sequence of bounded cubics.
 */
using FlatEdge = std::variant<PlanarLine, CircularArc, Curve, std::vector<FlatSpan>>;

/**
 * @brief Develops positive-weight splines with homogeneous controls (uw, vw, 0, w).
 * @param chart Neutral sheet chart.
 * @param curves Native parameter curves in boundary order.
 * @param target Positive error limit for cubic approximations.
 * @param error Optional diagnostic on rejection.
 * @return All edges in input order or no result on any failure.
 */
[[nodiscard]] std::optional<std::vector<FlatEdge>> FlattenCurves(
    const SheetChart&      chart,
    std::span<const Curve> curves,
    double                 target,
    DevelopError*          error = nullptr);

}

#endif
