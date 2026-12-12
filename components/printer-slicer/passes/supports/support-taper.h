/**
 * @file
 * @brief Records narrower alternatives for whole-job comparison on a fixed, qualified support
 * layout.
 */

#ifndef PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_TAPER_H
#define PRINTER_SLICER_PASSES_SUPPORTS_SUPPORT_TAPER_H

#include "../../layer.h"
#include "../../slice-error.h"
#include "../../support-timing.h"
#include "../../stop-token.h"

#include <span>

namespace XOS::PrinterSlicer::Detail {

/**
 * @brief Addresses a straight stroke by stable indices and holds alternate ordered endpoints.
 */
struct SupportTaper {
    /**
     * @brief Zero-based layer and path indices on the selected support layout.
     */
    std::size_t layer_, path_;
    /**
     * @brief Alternate start and end in the input XY frame.
     */
    glm::dvec2 a_, b_;
};

/**
 * @brief Accepts qualified material reductions when they also preserve or improve estimated job
 * time.
 * @param layers Complete model and full support paths.
 * @param changes Shorter strokes with the same lane, role, width and load-qualified cross-section.
 * @param timing Printer and motion settings for replaying exactly the planned G-code moves.
 * @param stop Job cancellation token.
 * @return NONE on success, or cancellation/resource failure.
 */
[[nodiscard]] SliceError SelectSupportTaper(
    std::span<Layer>        layers,
    std::span<SupportTaper> changes,
    const SupportTiming&    timing,
    StopToken               stop);

}

#endif
