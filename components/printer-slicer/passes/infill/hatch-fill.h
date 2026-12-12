/**
 * @file
 * @brief Declares the sparse and solid rectilinear fill pass.
 */

#ifndef PRINTER_SLICER_TOOLPATHS_HATCH_FILL_H
#define PRINTER_SLICER_TOOLPATHS_HATCH_FILL_H

#include "../../geometry/edge-index.h"
#include "../../slice-options.h"

#include <span>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Fills a layer after its wall paths using local comparisons to nearby sections.
 * @param sections Indexed sections for the whole job.
 * @param layerIndex Layer being printed.
 * @param origin Translation from local XY to the input coordinates.
 * @param options Hatch, skin, and resource settings.
 * @param pitch Pitch between adjacent solid beads in millimeters.
 * @param stop Cooperative cancellation.
 * @param layer Destination after any wall paths.
 * @param layers Layer schedule with immutable contours, indexed in bed order.
 * @return Failure or NONE.
 */
[[nodiscard]] SliceError HatchFill(
    std::span<const EdgeIndex> sections,
    std::size_t                layerIndex,
    glm::dvec2                 origin,
    const SliceOptions&        options,
    double                     pitch,
    StopToken                  stop,
    Layer&                     layer,
    std::span<const Layer>     layers);

}

#endif
