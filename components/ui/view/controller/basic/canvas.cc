/**
 * @file canvas.cc
 * @brief Draws application content into a retained offscreen Skia layer.
 */

#include "canvas.h"

#include "../../attr/attributes.h"
#include "common/functional/scope-exit.h"
#include "../../../renderer/paint-device-transform.h"

#include "include/core/SkCanvas.h"

#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief XML switch for independent canvas backing.
 */
constexpr char kLayerCacheAttribute[] = "layer-cache";

}

/**
 * @brief Use explicit redraws and property animations without a built-in frame callback.
 */
CanvasView::CanvasView() : Element(true, false) {
}

/**
 * @brief Configure offscreen caching through the same attribute used by CanvasBoard.
 * @param name Declarative property name.
 * @param value Serialized boolean or base element value.
 * @return True when the property was accepted.
 */
bool CanvasView::SetAttribute(std::string_view name, std::string_view value) {
    if (name != kLayerCacheAttribute) {
        return Element::SetAttribute(name, value);
    }
    const auto enabled = Detail::ParseBoolean(value);
    if (!enabled) {
        return false;
    }
    SetLayerCachingEnabled(*enabled);
    return true;
}

/**
 * @brief Invalidate retained output when its isolation mode changes.
 * @param enabled Whether this view maintains its own pixels.
 */
void CanvasView::SetLayerCachingEnabled(bool enabled) noexcept {
    if (cache_enabled_ != enabled) {
        cache_enabled_ = enabled;
        if (!enabled && !active_metrics_) {
            layer_.Reset();
        }
        RequestDraw();
    }
}

/**
 * @brief Read the current layer configuration.
 * @return True for an independently cached canvas.
 */
bool CanvasView::IsLayerCachingEnabled() const noexcept {
    return cache_enabled_;
}

/**
 * @brief Adapt the logical-pixel callback to the active drawing target.
 * @param handler Callback that borrows the current canvas, or empty.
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
    if (active_metrics_) {
        return *active_metrics_;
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
    if (!handler_ && !active_metrics_) {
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
    if (active_metrics_) {
        return;
    }
    if (!handler_) {
        layer_.Reset();
        return;
    }
    if (!cache_enabled_) {
        const auto handler = handler_;
        const auto metrics = CanvasMetrics::Resolve(
            SkSize::Make(bounds.width(), bounds.height()),
            Detail::PaintDeviceTransform::Get(canvas));
        active_metrics_ = &metrics;
        const Common::ScopeExit finish([this]() noexcept { active_metrics_ = nullptr; });

        /*
         * Element::PaintContents already isolates callback state and clips to the local outline.
         */
        (*handler)(canvas, bounds);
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
        active_metrics_      = &layer_.GetMetrics();
        const Common::ScopeExit reset([&]() noexcept { active_metrics_ = nullptr; });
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
    if (!cache_enabled_) {
        /*
         * A callback can change modes while using the old surface.
         */
        layer_.Reset();
    }
}

}
