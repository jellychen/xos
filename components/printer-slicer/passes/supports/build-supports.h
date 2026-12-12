/**
 * @file
 * @brief Declares the straight projected support pass.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_BUILD_SUPPORTS_H
#define PRINTER_SLICER_PASSES_SUPPORTS_BUILD_SUPPORTS_H

#include "../../geometry/edge-index.h"
#include "../../slice-options.h"
#include "../../support-timing.h"

#include <span>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Projects unsupported material into printable support ribs below the part.
 * @param sections Cross-sections in print order.
 * @param origin Translation back to input XY coordinates.
 * @param options Support angles, clearances, and limits.
 * @param stop Cooperative cancellation token.
 * @param layers Destination layers in print order.
 * @param timing Machine settings for checking the full and tapered alternatives.
 * @param tips Elevated point minima and hanging ridge samples from the original welded mesh, in
 * local coordinates.
 * @return Failure or NONE.
 */
[[nodiscard]] SliceError BuildSupports(
    std::span<const EdgeIndex>  sections,
    glm::dvec2                  origin,
    const SliceOptions&         options,
    StopToken                   stop,
    std::vector<Layer>&         layers,
    std::span<const glm::dvec3> tips   = {},
    const SupportTiming&        timing = {});
}

#endif
