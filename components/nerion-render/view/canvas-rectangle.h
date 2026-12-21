/**
 * @file canvas-rectangle.h
 * @brief Rectangle command recorded on a Canvas2D via fillRect().
 */

#ifndef NXR_RENDER_VIEW_CANVAS_RECTANGLE_H
#define NXR_RENDER_VIEW_CANVAS_RECTANGLE_H

#include "../core/color.h"
#include "../core/rect.h"

namespace XOS::Nerion {

/**
 * @brief Rectangle command recorded on a Canvas2D via fillRect().
 */
struct CanvasRectangle {
    /**
     * @brief Rectangle in logical pixels relative to the canvas origin.
     */
    Rect bounds_;

    /**
     * @brief Linear fill color with straight alpha.
     */
    Color color_;
};

}  // namespace XOS::Nerion
#endif
