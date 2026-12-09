/**
 * @file
 * @brief Identifies one layer's draw range in a preview index buffer.
 */

#ifndef PRINTER_SLICER_PREVIEW_LAYER_RANGE_H
#define PRINTER_SLICER_PREVIEW_LAYER_RANGE_H

#include <cstddef>

namespace XOS::PrinterSlicer {

/**
 * @brief A contiguous draw range consisting of one tessellated section slab.
 */
struct PreviewLayerRange {
    /**
     * @brief Original layer index in the array supplied to BuildPreviewMesh.
     */
    std::size_t layer_index_;
    /**
     * @brief Offset into the index buffer, counted in elements.
     */
    std::size_t first_index_;
    /**
     * @brief Number of triangle index elements. Zero indicates an empty layer.
     */
    std::size_t index_count_;
};

}

#endif
