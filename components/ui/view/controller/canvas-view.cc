/**
 * @file canvas-view.cc
 * @brief Invokes a scoped application Skia draw callback.
 */

#include "canvas-view.h"

#include <utility>

namespace XOS::UI {

/**
 * @brief Use explicit redraws and property animations without a built-in frame callback.
 */
CanvasView::CanvasView() : Element(true, false) {
}

/**
 * @brief Replace the drawing callback and invalidate the view.
 * @param handler Owned drawing function.
 */
void CanvasView::SetDrawHandler(std::function<void(SkCanvas&, const SkRect&)> handler) {
    handler_ =
        handler
            ? std::make_shared<std::function<void(SkCanvas&, const SkRect&)>>(std::move(handler))
            : nullptr;
    RequestDraw();
}

/**
 * @brief Invalidate custom drawing.
 */
void CanvasView::RequestDraw() noexcept {
    const auto& bounds = GetBounds();
    RequestDraw(SkRect::MakeWH(bounds.width(), bounds.height()));
}

/**
 * @brief Request a redraw retaining tiles outside the custom content change.
 * @param damage Changed rectangle in local logical pixels.
 */
void CanvasView::RequestDraw(const SkRect& damage) noexcept {
    InvalidatePaint(damage);
}

/**
 * @brief Compose the asset in the available logical bounds.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Element-local clip.
 */
void CanvasView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (auto handler = handler_) {
        (*handler)(canvas, bounds);
    }
}

}
