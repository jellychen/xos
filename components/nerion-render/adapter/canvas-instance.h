/**
 * @file canvas-instance.h
 * @brief Packed GPU instance for one Canvas2D rectangle.
 */

#ifndef NXR_RENDER_ADAPTER_CANVAS_INSTANCE_H
#define NXR_RENDER_ADAPTER_CANVAS_INSTANCE_H

#include "../core/color.h"

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Packed GPU instance for one Canvas2D rectangle.
 */
struct CanvasInstance {
    /**
     * @brief Clip-space left, top, width, and signed height.
     */
    std::array<float, 4> bounds_;

    /**
     * @brief Linear RGBA fill color with straight alpha.
     */
    Color color_;
};

}  // namespace XOS::Nerion::Detail
#endif
