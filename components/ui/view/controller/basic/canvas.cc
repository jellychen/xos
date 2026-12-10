/**
 * @file canvas.cc
 * @brief Draws application content into a retained offscreen Skia layer.
 */

#include "canvas.h"

#include "common/functional/scope-exit.h"

#include "include/core/SkCanvas.h"

#include <utility>

namespace XOS::UI {

/**
 * @brief Use explicit redraws and property animations without a built-in frame callback.
 */
CanvasView::CanvasView() : Element(true, false) {
}

/**
 * @brief Adapt the logical-pixel callback to the layer's drawing contract.
 * @param handler Callback that borrows the offscreen canvas, or empty.
 */
void CanvasView::SetPaintCallback(std::function<void(SkCanvas*)> handler) {
    if (handler) {
        SetDrawHandler(
            [draw = std::move(handler)](SkCanvas& canvas, const SkRect&) { draw(&canvas); });
    } else {
        SetDrawHandler({});
    }
}

/**
 * @brief Report render geometry without requiring the caller to inspect the raw canvas.
 * @return Current CanvasView dimensions and pixel ratios.
 */
CanvasMetrics CanvasView::GetCanvasMetrics() const noexcept {
    if (drawing_) {
        return layer_.GetMetrics();
    }
    const auto bounds = GetBounds();
    return CanvasMetrics::Resolve(
        SkSize::Make(bounds.width(), bounds.height()), GetLocalToDeviceTransform());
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
    if (!handler_ && !drawing_) {
        layer_.Reset();
    }
    RequestDraw();
}

/**
 * @brief Invalidate custom drawing.
 */
void CanvasView::RequestDraw() noexcept {
    full_damage_       = true;
    const auto& bounds = GetBounds();
    InvalidatePaint(SkRect::MakeWH(bounds.width(), bounds.height()));
}

/**
 * @brief Request a redraw retaining tiles outside the custom content change.
 * @param damage Changed rectangle in local logical pixels.
 */
void CanvasView::RequestDraw(const SkRect& damage) noexcept {
    const auto bounds = GetBounds();
    auto       local  = damage;
    if (local.isFinite() && local.intersect(SkRect::MakeWH(bounds.width(), bounds.height()))) {
        damage_.join(local);
        InvalidatePaint(local);
    }
}

/**
 * @brief Redraw pending content in logical coordinates and place it into the scene.
 * @param canvas Active destination or tile picture recorder.
 * @param bounds Element-local logical viewport.
 */
void CanvasView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (drawing_) {
        return;
    }
    if (!handler_) {
        layer_.Reset();
        return;
    }
    const auto status = layer_.Prepare(canvas, bounds);
    if (status == Detail::CanvasLayer::Status::UNAVAILABLE) {
        return;
    }
    if (status == Detail::CanvasLayer::Status::CREATED || full_damage_ || !damage_.isEmpty()) {
        const auto handler = handler_;
        const auto patch   = std::exchange(damage_, SkRect::MakeEmpty());
        const bool full =
            std::exchange(full_damage_, false) || status == Detail::CanvasLayer::Status::CREATED;
        const auto density   = layer_.GetMetrics().pixel_ratio_;
        auto&      offscreen = layer_.BeginUpdate();
        drawing_             = true;
        const Common::ScopeExit reset([&]() noexcept { drawing_ = false; });
        SkAutoCanvasRestore     restore(&offscreen, true);
        if (!full) {
            const auto pixels = SkRect::MakeLTRB(
                patch.left() * density.width(),
                patch.top() * density.height(),
                patch.right() * density.width(),
                patch.bottom() * density.height());
            offscreen.clipIRect(pixels.roundOut());
        }
        offscreen.clear(SK_ColorTRANSPARENT);
        offscreen.scale(density.width(), density.height());
        offscreen.clipRect(bounds);
        try {
            (*handler)(offscreen, bounds);
        } catch (...) {
            full_damage_ = true;
            throw;
        }
    }
    layer_.Paint(canvas, bounds);
}

}
