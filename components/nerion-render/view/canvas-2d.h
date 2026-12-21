/**
 * @file canvas-2d.h
 * @brief Retained list of simple 2D commands. A CanvasView paints these commands in order.
 */

#ifndef NXR_RENDER_VIEW_CANVAS_2D_H
#define NXR_RENDER_VIEW_CANVAS_2D_H

#include "canvas-rectangle.h"

#include <span>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Retained list of simple 2D commands. A CanvasView paints these commands in order.
 */
class Canvas2D final {
public:

    /**
     * @brief Append a filled rectangle in top-left logical coordinates.
     * @param bounds Rectangle in logical pixels relative to the canvas.
     * @param color Linear RGBA color with straight alpha.
     */
    void FillRect(Rect bounds, Color color);

    /**
     * @brief Remove all commands while retaining space for the next update.
     */
    void Clear() noexcept {
        rectangles_.clear();
    }

    /**
     * @brief Borrow the recorded commands until the next canvas edit.
     */
    [[nodiscard]] std::span<const CanvasRectangle> Rectangles() const noexcept {
        return rectangles_;
    }

private:

    /**
     * @brief Rectangles in painting order.
     */
    std::vector<CanvasRectangle> rectangles_;
};

}  // namespace XOS::Nerion
#endif
