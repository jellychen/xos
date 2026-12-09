/**
 * @file
 * @brief Plans a travel sequence without changing extrusion geometry.
 */

#ifndef PRINTER_SLICER_FORMATS_PLAN_GCODE_PATHS_H
#define PRINTER_SLICER_FORMATS_PLAN_GCODE_PATHS_H

#include "../gcode.h"

#include <utility>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Borrowed path and whether to traverse its two endpoints in reverse order.
 */
using GcodePath = std::pair<const Toolpath*, bool>;

/**
 * @brief Applies the shared retraction rule to one potential or emitted travel.
 * @param layer Normalized source contours.
 * @param from Departure position in model XY.
 * @param to Destination position in model XY.
 * @param printed Whether extrusion has started in the job.
 * @param betweenSparse Whether both endpoints belong to same-layer sparse infill.
 * @param width Width of the extrusion after travel.
 * @param options Travel and retraction settings.
 * @return True when the move requires a retraction and its matching prime.
 */
[[nodiscard]] bool NeedsGcodeRetraction(
    const Layer&        layer,
    glm::dvec2          from,
    glm::dvec2          to,
    bool                printed,
    bool                betweenSparse,
    double              width,
    const GcodeOptions& options);

/**
 * @brief Orders support first and minimizes travel within compatible fill runs.
 * @param layer Existing deposition paths.
 * @param position Current nozzle position in input XY.
 * @param printed Whether extrusion has already begun.
 * @param options Travel costs and optimization toggle.
 * @return Borrowed paths in emission order.
 */
[[nodiscard]] std::vector<GcodePath>
PlanGcodePaths(const Layer& layer, glm::dvec2 position, bool printed, const GcodeOptions& options);

}

#endif
