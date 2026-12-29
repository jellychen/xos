/**
 * @file radio-button.h
 * @brief Defines a mutually exclusive desktop option.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_RADIO_BUTTON_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_RADIO_BUTTON_H

#include "check-box.h"

namespace XOS::UI {

/**
 * @brief Represents one selected option within a named sibling group.
 */
class RadioButton final : public CheckBox {
public:

    /**
     * @brief Create an unchecked option.
     * @param text Initial caption.
     */
    explicit RadioButton(std::string_view text = {});

    /**
     * @brief Apply group, checked or inherited attributes.
     * @param name Declarative property.
     * @param value Attribute value.
     * @return True when the value was applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

private:

    /**
     * @brief Identify this control to a native accessibility client.
     * @return The role matching this control's interaction.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override;

    /**
     * @brief Select this radio option and deselect checked siblings in the same group.
     */
    void Activate() override;

    /**
     * @brief Route text editing commands from the native input system.
     * @param event Input or control event being dispatched.
     * @return True if the input was consumed.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Paint the circular radio selection indicator.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical bounds reserved for the indicator.
     */
    void DrawIndicator(SkCanvas& canvas, const SkRect& bounds) const override;

    /**
     * @brief Sibling selection group name. Empty means the parent's default group.
     */
    std::string group_;
};

}

#endif
