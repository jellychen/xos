/**
 * @file
 * @brief Selects a bounded range of slices to represent as a display mesh.
 */

#ifndef PRINTER_SLICER_PREVIEW_OPTIONS_H
#define PRINTER_SLICER_PREVIEW_OPTIONS_H

#include <cstddef>
#include <limits>
#include <stop_token>

namespace XOS::PrinterSlicer {

/**
 * @brief Defines the layer window and output budget for section tessellation.
 */
struct PreviewOptions {
    /**
     * @brief First selected index in the supplied layer array.
     */
    std::size_t first_layer_ = 0;
    /**
     * @brief Maximum number of consecutive layers to include.
     */
    std::size_t layer_count_ = std::numeric_limits<std::size_t>::max();
    /**
     * @brief Maximum number of triangles across the requested window.
     */
    std::size_t triangle_limit_ = 2000000;
    /**
     * @brief Cooperative cancellation request checked during tessellation.
     */
    std::stop_token stop_;
};

}

#endif
