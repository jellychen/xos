/**
 * @file canvas-pass.h
 * @brief Blend consecutive 2D rectangles as one instanced draw in view painting order.
 */

#ifndef NXR_RENDER_ADAPTER_CANVAS_PASS_H
#define NXR_RENDER_ADAPTER_CANVAS_PASS_H

#include "../pixel-rect.h"

#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Blend consecutive 2D rectangles as one instanced draw in view painting order.
 */
struct CanvasPass {
    /**
     * @brief Destination index in the frame target list.
     */
    unsigned target_;

    /**
     * @brief Target-local scissor shared by the batch.
     */
    PixelRect clip_;

    /**
     * @brief First rectangle in the frame's shared instance list.
     */
    std::size_t first_;

    /**
     * @brief Number of rectangles in the batch.
     */
    std::size_t count_;
};

}  // namespace XOS::Nerion::Detail
#endif
