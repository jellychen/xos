/**
 * @file
 * @brief Declares the default layer planning pass and schedule checks.
 */

#ifndef PRINTER_SLICER_PLANNING_PLAN_LAYERS_H
#define PRINTER_SLICER_PLANNING_PLAN_LAYERS_H

#include "../../layer.h"
#include "../../mesh/mesh-index.h"
#include "../../slice-options.h"

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Chooses fixed or geometry-dependent layer heights.
 * @param mesh Validated mesh and its vertical index.
 * @param options Layer planning settings.
 * @param stop Cooperative cancellation.
 * @param layers Destination schedule.
 * @return Failure or NONE.
 * @throws std::bad_alloc If the schedule cannot be allocated.
 */
[[nodiscard]] SliceError PlanLayers(
    const MeshIndex&    mesh,
    const SliceOptions& options,
    StopToken           stop,
    std::vector<Layer>& layers);

/**
 * @brief Checks schedule invariants and adjusts sample planes at critical vertices.
 * @param mesh Validated mesh and its vertex heights.
 * @param options Limits for the schedule.
 * @param layers Schedule from the default or a replacement stage.
 * @return Failure or NONE.
 */
[[nodiscard]] SliceError
CheckSchedule(const MeshIndex& mesh, const SliceOptions& options, std::vector<Layer>& layers);

}

#endif
