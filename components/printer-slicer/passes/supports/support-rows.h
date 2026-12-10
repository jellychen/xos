/**
 * @file
 * @brief Samples overhangs in a coordinate frame aligned with each model island.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_ROWS_H
#define PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_ROWS_H

#include "../../geometry/edge-index.h"

#include <optional>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Finds the prevailing direction of the outer boundary, weighted by edge length.
 * @param contour Source island in input XY.
 * @return Unit vector along the sampling rows.
 */
[[nodiscard]] glm::dvec2 SupportRowDirection(const Contour& contour) noexcept;

/**
 * @brief Subdivides transverse bands between outline extrema to include narrow features.
 * @param current Upper model layer.
 * @param lower Layer immediately beneath the upper model.
 * @param section Upper boundary index in local XY.
 * @param previous Lower boundary index in local XY.
 * @param island Outer contour index in the upper layer.
 * @param origin Input coordinates of the local origin.
 * @param normal Unit transverse direction.
 * @param spacing Maximum row spacing in millimeters.
 * @param lateral Transverse allowance around preceding edges on successive sloping layers.
 * @return Local offsets of sampling rows, or no value if the row budget is exceeded.
 */
[[nodiscard]] std::optional<std::vector<double>> SupportRowOffsets(
    const Layer&     current,
    const Layer&     lower,
    const EdgeIndex& section,
    const EdgeIndex& previous,
    std::size_t      island,
    glm::dvec2       origin,
    glm::dvec2       normal,
    double           spacing,
    double           lateral);

}

#endif
