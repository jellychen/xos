/**
 * @file check-box.h
 * @brief Declares a checkable button and its value-change event.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_CHECK_BOX_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_CHECK_BOX_H

#include "button.h"

namespace XOS::UI {

/**
 * @brief Presents an independent checked state and an optional text caption.
 */
class CheckBox : public Button {
public:

    /**
     * @brief Construct an unchecked control.
     * @param text Initial UTF-8 caption.
     */
    explicit CheckBox(std::string_view text = {});

    /**
     * @brief Parse the checked attribute or an inherited property.
     * @param name Declarative property.
     * @param value Attribute value to parse.
     * @return True for a recognized valid attribute.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Set checked state programmatically.
     * @param checked True to select the control.
     */
    void SetChecked(bool checked) noexcept;

    /**
     * @brief Observe the current checked state.
     * @return True when checked.
     */
    [[nodiscard]] bool IsChecked() const noexcept;

    /**
     * @brief Install a handler for checked changes caused by activation.
     * @param callback New receiver or empty to clear.
     */
    void SetOnCheckedChanged(std::function<void(bool)> callback);

protected:

    /**
     * @brief Logical marker height selected by a derived control during construction.
     */
    float indicator_height_ = 16;

    /**
     * @brief Identify this control to a native accessibility client.
     * @return The role matching this control's interaction.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override;

    /**
     * @brief Supply this control's current accessible text or state.
     * @param node Snapshot receiving the control's public properties.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override;

    /**
     * @brief Measure the check indicator and optional caption.
     * @return Logical content size.
     */
    [[nodiscard]] SkSize MeasureContent() const override;

    /**
     * @brief Draw the check indicator and caption.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical control bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Toggle checked state, then emit the semantic change and click events.
     */
    void Activate() override;

    /**
     * @brief Toggle indicator as used by the checkbox, switch or radio button.
     * @param canvas Borrowed local canvas.
     * @param bounds Rectangle reserved for the indicator.
     */
    virtual void DrawIndicator(SkCanvas& canvas, const SkRect& bounds) const;

    /**
     * @brief Get the width needed by the specific indicator artwork.
     * @return Width in logical pixels.
     */
    [[nodiscard]] virtual float GetIndicatorWidth() const noexcept;

    /**
     * @brief Read the current indicator fill after pressed and disabled feedback.
     * @param unselected Alternate track fill for a binary switch.
     * @return ARGB fill color.
     */
    [[nodiscard]] SkColor GetIndicatorFill(std::optional<SkColor> unselected = {}) const noexcept;

    /**
     * @brief Read the current outline color.
     * @return ARGB border tint.
     */
    [[nodiscard]] SkColor GetIndicatorBorder() const noexcept;

    /**
     * @brief Read the authored outline tint before any interaction-state adjustments.
     * @return Configured border color.
     */
    [[nodiscard]] SkColor GetIndicatorBorderColor() const noexcept;

    /**
     * @brief Read the selected indicator's contrasting mark tint.
     * @return ARGB mark color.
     */
    [[nodiscard]] SkColor GetIndicatorMark() const noexcept;

    /**
     * @brief Apply a semantic state change and emit the value event.
     * @param checked Newly selected state.
     */
    void ChangeChecked(bool checked);

private:

    /**
     * @brief Checked state selected by the user or application.
     */
    bool checked_ = false;

    /**
     * @brief Fill for an unselected square or radio indicator.
     */
    SkColor indicator_color_ = SK_ColorWHITE;

    /**
     * @brief Boundary color shared by the off state and switch rails.
     */
    SkColor indicator_border_color_ = 0xFF777D8C;

    /**
     * @brief Check mark and radio dot on the selected fill.
     */
    SkColor indicator_mark_color_ = SK_ColorWHITE;

    /**
     * @brief Shared callback retained during reentrant value delivery.
     */
    std::shared_ptr<std::function<void(bool)>> changed_;
};

}

#endif
