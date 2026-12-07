/**
 * @file canvas-view.h
 * @brief Exposes a programmable Skia drawing view.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CANVAS_VIEW_H
#define NXR_UI_VIEW_CONTROLLER_CANVAS_VIEW_H

#include "../base/element.h"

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
     * @brief Draw the current content through Skia.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical content area.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Shared drawing callback retained through reentrant updates.
     */
    std::shared_ptr<std::function<void(SkCanvas&, const SkRect&)>> handler_;
};

}

#endif
