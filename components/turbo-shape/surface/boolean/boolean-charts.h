/**
 * @file boolean-charts.h
 * @brief Per-polygon UV sampling for newly clipped corners.
 */

#ifndef TS_SURFACE_BOOLEAN_BOOLEAN_CHARTS_H
#define TS_SURFACE_BOOLEAN_BOOLEAN_CHARTS_H

#include "boolean/face-origin.h"
#include "surface/mesh.h"

#include <span>

namespace XOS::TS::Surface::Detail {

/**
 * @brief Samples each chart only on the face that contributed the output polygon.
 * @param source One immutable input solid.
 * @param side Zero for the running solid, one for the next operand.
 * @param points Double-precision intersection points in destination vertex order.
 * @param origins Source side and face per destination polygon.
 * @param corners Matching source corner or SIZE_MAX for each destination halfedge.
 * @param output Private candidate containing copied property columns.
 * @return False for an unresolved or nonfinite texture sample.
 */
[[nodiscard]] bool TransferBooleanCharts(
    const Mesh&                    source,
    size_t                         side,
    std::span<const glm::dvec3>    points,
    std::span<const BooleanOrigin> origins,
    std::span<const size_t>        corners,
    Mesh&                          output);

}

#endif
