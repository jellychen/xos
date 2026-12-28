/**
 * @file v.h
 * @brief Manage a tap or held-key sculpt adjustment above one dashboard.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BRUSH_ADJUST_V_H
#define APP_SR3D_COMPONENTS_MODULE_BRUSH_ADJUST_V_H

#include "m.h"
#include "app/sr3d/event/action.h"
#include "components/ui/backend/window.h"
#include "components/ui/view/base/element-group.h"

#include <string>

namespace XOS::Sr3d::Detail {

/**
 * @brief Preview a brush adjustment at the initial contact until accepted or cancelled.
 */
class BrushAdjust final : public UI::ElementGroup {
public:

    /**
     * @brief Create an initially hidden overlay.
     * @param events Window-local publisher.
     */
    explicit BrushAdjust(const std::shared_ptr<WindowEvents>& events);

    /**
     * @brief Observe native pointer coordinates without taking ordinary brush input.
     * @param phase Pointer boundary notification.
     * @param event Window coordinates before dispatch to child controls.
     */
    void Pointer(UI::Window::PointerPhase phase, const UI::PointerEvent& event);

    /**
     * @brief Start one preview at the most recent canvas position.
     * @param canvas Drawable area below the mode toolbar.
     * @param radius Current radius in logical pixels.
     * @param strength Current strength in percent.
     * @param editStrength Adjust strength instead of radius.
     * @param animate Whether motion is enabled.
     */
    void Begin(SkRect canvas, int radius, int strength, bool editStrength, bool animate);

    /**
     * @brief Handle numeric entry, fine motion, confirmation and cancellation.
     * @param key Native shortcut.
     * @return True while the adjustment owns keyboard input.
     */
    [[nodiscard]] bool HandleKey(const UI::KeyEvent& key);

    /**
     * @brief Discard a preview when its canvas or owner changes.
     * @param lostFocus Reset held keys and buttons on focus loss.
     */
    void Cancel(bool lostFocus = false);

    [[nodiscard]] SkPoint PointerPosition() const noexcept { return pointer_; }

    /**
     * @brief Check whether replacing pointer targets would interrupt a drag.
     * @return True for a held pointer button.
     */
    [[nodiscard]] bool Dragging() const noexcept {
        return dragging_;
    }

    /**
     * @brief Keep the adjustment open when a mesh revision uses the same viewport.
     * @param canvas Latest logical canvas bounds.
     * @return True if the original anchor still has the same reference frame.
     */
    [[nodiscard]] bool SameCanvas(const SkRect& canvas) const noexcept {
        return canvas_ == canvas;
    }

private:

    /**
     * @brief Repaint only the overlay and the corresponding numeric control.
     */
    void Preview();
    /**
     * @brief Dismiss before dispatch to allow synchronous workspace replacement.
     * @param commit Publish a changed value to the document.
     */
    void Finish(bool commit);
    /**
     * @brief Draw the actual brush footprint and an optional strength dial.
     * @param canvas Window drawing context.
     * @param bounds Overlay bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Borrow the window for previews and route commits through its action publisher.
     */
    std::weak_ptr<WindowEvents> events_;
    Dispatch                    send_;

    /**
     * @brief Retain the card and its numeric label only during adjustment.
     */
    std::shared_ptr<UI::Element> bubble_;
    std::shared_ptr<UI::Element> caption_;

    /**
     * @brief Clip rectangle, latest pointer and stationary brush center in window points.
     */
    SkRect  canvas_ = SkRect::MakeEmpty();
    SkPoint pointer_{};
    SkPoint anchor_{};

    /**
     * @brief Brush footprint in pixels, then starting and previewed values in pixels or percent.
     */
    int radius_  = 0;
    int initial_ = 0;
    int value_   = 0;

    /**
     * @brief Active parameter, pointer capture, F latch and fine adjustment.
     */
    bool strength_ = false;
    bool dragging_ = false;
    bool held_     = false;
    bool fine_     = false;

    /**
     * @brief Accumulated drag in logical pixels and optional uncommitted numeric input.
     */
    BrushAdjustment motion_;
    std::string     digits_;
};

}

#endif
