/**
 * @file
 * @brief Declares the bed-connected tree support pass.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_TREE_SUPPORTS_H
#define PRINTER_SLICER_PASSES_SUPPORTS_TREE_SUPPORTS_H

#include "../../geometry/edge-index.h"
#include "../../slice-options.h"

#include <span>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Builds tapered support branches and retains only routes that reach the bed.
 * @param sections Indexed geometry of the model in ascending Z.
 * @param origin Translation from local to input XY.
 * @param options Support process settings.
 * @param stop Cooperative cancellation.
 * @param layers Toolpath destination.
 * @return Failure or NONE.
 */
[[nodiscard]] SliceError BuildTreeSupports(
    std::span<const EdgeIndex> sections,
    glm::dvec2                 origin,
    const SliceOptions&        options,
    StopToken                  stop,
    std::vector<Layer>&        layers);

}

#endif
