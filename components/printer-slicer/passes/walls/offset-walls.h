/**
 * @file
 * @brief Declares the contour erosion and wall path pass.
 */

#ifndef PRINTER_SLICER_TOOLPATHS_OFFSET_WALLS_H
#define PRINTER_SLICER_TOOLPATHS_OFFSET_WALLS_H

#include "../../geometry/edge-index.h"
#include "../../slice-options.h"

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Generates the requested inset walls and narrowly fitted extrusion.
 * @param index Section boundary lookup in local XY.
 * @param origin Offset from local XY to input coordinates.
 * @param options Wall and path settings.
 * @param pitch Nominal spacing of neighboring beads in millimeters.
 * @param stop Cooperative cancellation.
 * @param layer Destination layer with its source rings.
 * @return Failure or NONE.
 */
[[nodiscard]] SliceError BuildWalls(
    const EdgeIndex&    index,
    glm::dvec2          origin,
    const SliceOptions& options,
    double              pitch,
    std::stop_token     stop,
    Layer&              layer);

}

#endif
