/**
 * @file canvas-info.h
 * @brief Canvas storage and presentation metadata.
 */

#ifndef XOS_PICASSO_CORE_CANVAS_INFO_H
#define XOS_PICASSO_CORE_CANVAS_INFO_H

#include "../images/pixel-buffer.h"

#include <optional>

namespace XOS::Picasso {

/**
 * @brief Describes how the canvas's native raster reaches its destination.
 */
enum class CanvasTarget {
    /**
     * @brief Draws straight into a supplied Image.
     */
    IMAGE,

    /**
     * @brief Draws into caller-owned native 32-bit pixels.
     */
    DIRECT_MEMORY,

    /**
     * @brief Exports into a strided external pixel layout on flush.
     */
    CONVERTED_MEMORY,

    /**
     * @brief Submits the rendered image through a display or window adapter.
     */
    WINDOW,

    /**
     * @brief Captures commands without a physical presentation buffer.
     */
    RECORDING,

    /**
     * @brief Offscreen hardware surface with a native readback raster.
     */
    GPU,
};

/**
 * @brief Current canvas extent, native raster layout, and known presentation metadata.
 */
struct CanvasInfo {
    /**
     * @brief Raster width in device pixels.
     */
    int width_;

    /**
     * @brief Raster height in device pixels.
     */
    int height_;

    /**
     * @brief Byte distance between native scanline starts.
     */
    std::size_t raster_stride_;

    /**
     * @brief Observed alignment of the raster base, capped at 64 bytes.
     */
    std::size_t raster_alignment_;

    /**
     * @brief Observed alignment shared by scanline starts, capped at 64 bytes.
     */
    std::size_t raster_row_alignment_;

    /**
     * @brief Native pixel encoding used for drawing.
     */
    PixelFormat raster_format_;

    /**
     * @brief Category of destination that receives the native raster.
     */
    CanvasTarget target_;

    /**
     * @brief Known output format, when supplied by the adapter.
     */
    std::optional<PixelFormat> output_format_;

    /**
     * @brief Known output byte stride, when supplied by the adapter.
     */
    std::optional<std::size_t> output_stride_;

    /**
     * @brief Physical display arrangement, independent of internal gray antialias coverage.
     */
    SubpixelOrder subpixel_order_;
};

}

#endif
