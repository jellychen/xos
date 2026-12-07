/**
 * @file canvas-view.h
 * @brief Paints 2D commands inside a view. Add it after a SceneView to form a HUD.
 */

#ifndef NXR_VIEW_CANVAS_VIEW_H
#define NXR_VIEW_CANVAS_VIEW_H

#include "canvas-2d.h"
#include "view.h"

namespace XOS::Nerion {

/**
 * @brief Paints 2D commands inside a view. Add it after a SceneView to form a HUD.
 */
class CanvasView final : public View {
public:

    /**
     * @brief Borrow a canvas that remains alive while the view is in use.
     * @param canvas Borrowed retained 2D commands.
     */
    explicit CanvasView(const Canvas2D& canvas) noexcept : canvas_(canvas) {
    }

    /**
     * @brief Reject temporary canvases because the view retains a reference.
     */
    explicit CanvasView(const Canvas2D&&) = delete;

    /**
     * @brief Access the canvas borrowed by this view.
     */
    [[nodiscard]] const Canvas2D& Canvas() const noexcept {
        return canvas_;
    }

private:

    /**
     * @brief Commands retained by the application.
     */
    const Canvas2D& canvas_;
};

}  // namespace XOS::Nerion
#endif
