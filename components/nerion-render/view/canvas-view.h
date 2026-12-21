/**
 * @file canvas-view.h
 * @brief Paints 2D commands inside a view. Add it after a SceneView to form a HUD.
 */

#ifndef NXR_RENDER_VIEW_CANVAS_VIEW_H
#define NXR_RENDER_VIEW_CANVAS_VIEW_H

#include "canvas-2d.h"
#include "view.h"

#include <memory>
#include <stdexcept>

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
    explicit CanvasView(const Canvas2D& canvas) noexcept : canvas_(&canvas) {
    }

    /**
     * @brief Retain drawing commands until this View is destroyed.
     * @param canvas Owned 2D commands.
     * @throws std::invalid_argument If the handle is empty.
     */
    explicit CanvasView(const std::shared_ptr<const Canvas2D>& canvas)
        : owner_(canvas), canvas_(owner_.get()) {
        if (!canvas_) {
            throw std::invalid_argument("CanvasView requires a canvas");
        }
    }

    /**
     * @brief Reject temporary canvases because the view retains a reference.
     */
    explicit CanvasView(const Canvas2D&&) = delete;

    /**
     * @brief Access the canvas borrowed by this view.
     */
    [[nodiscard]] const Canvas2D& Canvas() const noexcept {
        return *canvas_;
    }

private:

    /**
     * @brief Optional ownership of the Canvas2D command list.
     */
    std::shared_ptr<const Canvas2D> owner_;

    /**
     * @brief Observes the owned or borrowed Canvas2D command list.
     */
    const Canvas2D* canvas_{};
};

}  // namespace XOS::Nerion
#endif
