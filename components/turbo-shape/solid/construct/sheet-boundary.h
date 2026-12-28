/**
 * @file sheet-boundary.h
 * @brief Checks the control hulls of projected sheet boundaries.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_CONSTRUCT_SHEET_BOUNDARY_H
#define TS_SOLID_CONSTRUCT_SHEET_BOUNDARY_H

#include "plane-loops.h"

#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
/**
 * @brief Local model coordinates along the orthonormal plane axes.
 * @param chart Shared support chart.
 * @param point World point.
 * @return Signed distances from the chart origin.
 */
[[nodiscard]] inline glm::dvec2 SheetPoint(const PlanarChart& chart, glm::dvec3 point) {
    const auto delta = point - chart.frame_.origin_;
    return {glm::dot(delta, chart.frame_.du_), glm::dot(delta, chart.frame_.dv_)};
}

/**
 * @brief Builds a certified set of planar boundary polylines.
 * @param edges Original spatial curves.
 * @param chart Shared support plane.
 * @param cycles Directed uses for each ring.
 * @param limit Maximum chord height in model space.
 * @param rings Destination samples.
 * @param error Largest accepted chord error.
 * @param open One flag per chain, omitted for a set of closed rings.
 * @return True if the chord projections are monotone and the budget was met.
 */
[[nodiscard]] bool SheetBoundary(
    std::span<const Curve>                edges,
    const PlanarChart&                    chart,
    std::span<const PlaneLoops::Cycle>    cycles,
    double                                limit,
    std::vector<std::vector<glm::dvec2>>& rings,
    double&                               error,
    std::span<const unsigned char>        open = {});
}

}

#endif
