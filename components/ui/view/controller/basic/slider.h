/**
 * @file slider.h
 * @brief Declares an interactive normalized value slider.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_SLIDER_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_SLIDER_H

#include "progress-bar.h"

namespace XOS::UI {

/**
 * @brief Allows mouse dragging to select a continuous progress value.
 */
class Slider final : public ProgressBar {
public:

    /**
     * @brief Set shared progress properties or slider thumb and focus colors.
     * @param name Declarative property name.
     * @param value Borrowed property value.
     * @return True when accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Register a callback for value changes caused by dragging.
     * @param callback Listener receiving the normalized value, or empty to clear.
     */
    void SetOnValueChanged(std::function<void(float)> callback);

private:

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
    AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibilityRole::SLIDER;
    }

    /**
     * @brief Apply a value change requested by assistive technology.
     * @param value Accessible range value to apply.
     * @return True if the change to accessible range value was accepted.
     */
    bool SetAccessibleRangeValue(double value) override {
        SetValue(static_cast<float>(value));
        return true;
    }

    /**
     * @brief Draw the progress track and overlaid slider thumb.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical slider bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Advertise a draggable slider track.
     * @return Open-hand cursor.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Keep a closed hand while adjusting the slider.
     * @param position Unused pointer position in local logical pixels.
     * @param captured True when the slider owns the pointer.
     * @return The cursor for the current gesture or hover state.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKindAt(SkPoint position, bool captured)
        const noexcept override;

    /**
     * @brief Capture a drag and update the value from the pointer coordinate.
     * @param event Element-local input.
     * @return True while handling the drag.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Adjust the slider with arrows, Home and End keys.
     * @param event Portable input command.
     * @return True when the slider handles the command.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Make the slider a keyboard focus destination.
     * @return True for a slider.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Refresh the focus ring on focus changes.
     * @param focused Whether the slider receives keyboard input.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Publish one event and typed notification for a committed normalized value.
     * @param value Current normalized value.
     */
    void OnValueChanged(float value) override;

    /**
     * @brief Current thumb fill.
     */
    SkColor thumb_color_ = 0xFFFAFBFD;

    /**
     * @brief Focus outline color.
     */
    SkColor focus_color_ = 0xFF1768D1;

    /**
     * @brief Horizontal offset from the thumb's center at the time it was grabbed.
     */
    float grab_ = 0;

    /**
     * @brief Drag start used by the slider.
     */
    float drag_start_ = 0;

    /**
     * @brief Shared callback retained while reporting a new value.
     */
    std::shared_ptr<std::function<void(float)>> changed_;

    /**
     * @brief True while the current pointer drag is active.
     */
    bool dragging_ = false;
};

}

#endif
