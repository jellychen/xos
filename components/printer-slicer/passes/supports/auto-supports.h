/**
 * @file
 * @brief Declares the regional automatic support planner.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_AUTO_SUPPORTS_H
#define PRINTER_SLICER_PASSES_SUPPORTS_AUTO_SUPPORTS_H

#include "../../geometry/edge-index.h"
#include "../../slice-options.h"
#include "../../support-timing.h"

#include <span>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Covers sampled overhangs with a material-aware combination of admissible structures.
 * @param sections Indexed model geometry for each deposition layer.
 * @param origin Translation from local XY to input coordinates.
 * @param options Print process, placement, and optional calibrated loads.
 * @param stop Cooperative cancellation.
 * @param layers Path and contact destination on successful slicing.
 * @param timing Machine settings for checking the full and tapered alternatives.
 * @param tips Elevated point minima and hanging ridge samples from the original welded mesh, in
 * local coordinates.
 * @return Failure with the relevant layer index, or NONE.
 */
[[nodiscard]] SliceError BuildAutoSupports(
    std::span<const EdgeIndex>  sections,
    glm::dvec2                  origin,
    const SliceOptions&         options,
    StopToken                   stop,
    std::vector<Layer>&         layers,
    std::span<const glm::dvec3> tips   = {},
    const SupportTiming&        timing = {});
}

#endif
