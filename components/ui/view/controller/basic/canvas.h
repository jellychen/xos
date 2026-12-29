/**
 * @file canvas.h
 * @brief Exposes a programmable Skia drawing view.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_CANVAS_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_CANVAS_H

#include "../../../renderer/canvas-layer.h"
#include "../../base/element.h"

namespace XOS::UI {

/**
 * @brief Hosts caller-provided Skia drawing in a Yoga rectangle.
 */
class CanvasView final : public Element {
public:

    /**
     * @brief Create a drawing view whose paint callback runs in response to invalidation.
     */
    CanvasView();

    /**
     * @brief Apply XML layer-cache or a standard element attribute.
     * @param name Attribute name.
     * @param value Serialized attribute value.
     * @return True when accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Choose independent cached pixels or direct painting into the scene.
     * @param enabled True (default) to isolate drawing on a retained offscreen surface.
     * @details Direct handlers draw the current clip from application state and blend with
     *          the scene. An ancestor tile cache can retain their output collectively.
     */
    void SetLayerCachingEnabled(bool enabled) noexcept;

    /**
     * @brief Query the configured drawing mode.
     * @return True when this view uses an independent offscreen layer.
     */
    [[nodiscard]] bool IsLayerCachingEnabled() const noexcept;

    /**
     * @brief Paint content into the active logical canvas on the UI thread.
     * @param handler Receiver for the borrowed canvas, or empty to clear the content.
     * @details Coordinates are logical pixels. The pointer is valid only in the callback.
     *          Draw the contents of the current clip from application state.
     */
    void SetPaintCallback(std::function<void(SkCanvas*)> handler);

    /**
     * @brief Return logical dimensions, physical backing size and per-axis pixel ratios.
     * @return Rendering parameters from the active paint or current window geometry.
     */
    [[nodiscard]] CanvasMetrics GetCanvasMetrics() const noexcept;

    /**
     * @brief Install a custom drawing function.
     * @param handler Receiver for the borrowed canvas and logical bounds, or empty.
     */
    void SetDrawHandler(std::function<void(SkCanvas&, const SkRect&)> handler);

    /**
     * @brief Request a native redraw after changing custom content.
     */
    void RequestDraw() noexcept;

    /**
     * @brief Request a native redraw for a known rectangle of changed custom content.
     * @param damage Changed rectangle in element-local logical pixels.
     */
    void RequestDraw(const SkRect& damage) noexcept;

private:

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
    AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibleImageRole();
    }

    /**
     * @brief Refresh all caller-drawn pixels on the next system paint.
     */
    void OnContentInvalidated() noexcept override {
        full_damage_ = true;
    }

    /**
     * @brief Refresh the offscreen layer when needed and composite its image.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical content area.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Shared drawing callback retained through reentrant updates.
     */
    std::shared_ptr<std::function<void(SkCanvas&, const SkRect&)>> handler_;

    /**
     * @brief Backing surface and snapshot for this view.
     */
    Detail::CanvasLayer layer_;

    /**
     * @brief Pending localized damage in logical coordinates.
     */
    SkRect damage_ = SkRect::MakeEmpty();

    /**
     * @brief Whether the next update must clear and repaint the entire layer.
     */
    bool full_damage_ = true;

    /**
     * @brief Geometry at callback entry, borrowed until the handler returns.
     */
    const CanvasMetrics* active_metrics_ = nullptr;

    /**
     * @brief True when callbacks draw on an independent retained surface.
     */
    bool cache_enabled_ = true;
};

}

#endif
