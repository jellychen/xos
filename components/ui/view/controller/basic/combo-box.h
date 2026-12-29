/**
 * @file combo-box.h
 * @brief Defines a themed selection control with a virtualized anchored list.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_COMBO_BOX_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_COMBO_BOX_H

#include "button.h"

#include <optional>

namespace XOS::UI {

class ListView;

/**
 * @brief Chooses an item by index and displays its label on a collapsed trigger.
 */
class ComboBox final : public Button {
public:

    /**
     * @brief Receives the committed index or no value when a selection is cleared.
     */
    using SelectionHandler = std::function<void(std::optional<std::size_t>)>;

    /**
     * @brief Construct a closed dropdown with no selection.
     */
    ComboBox();

    /**
     * @brief Configure items, selection, popup colors or inherited button and layout attributes.
     * @param name Declarative attribute name.
     * @param value Attribute token. The items attribute separates labels with a vertical bar.
     * @return True when recognized and applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Update the trigger and the visible option captions.
     * @param size Positive finite font size in logical pixels.
     * @return True when accepted.
     */
    bool SetFontSize(float size) override;

    /**
     * @brief Replace the item model and keep the selected index if it is still valid.
     * @param items Owned labels, with duplicate labels distinguished by index.
     * @return True when the new count fits the list model.
     */
    bool SetItems(std::vector<std::string> items);

    /**
     * @brief Resize the dropdown while keeping its selection and keyboard focus.
     * @param size Preferred width and maximum height in logical pixels. Zero width follows the
     *             trigger. Height must be between 1 and 32767.
     * @return True when the size was accepted.
     */
    bool SetOptionsSize(SkSize size);

    /**
     * @brief Resize the virtual rows of an open or closed dropdown.
     * @param height Logical row height between 1 and 32767.
     * @return True when the row height was accepted.
     */
    bool SetOptionRowHeight(float height);

    /**
     * @brief Set the gap between the trigger edge and the options panel.
     * @param gap Logical pixels from zero to 64.
     * @return True when valid. A changed gap dismisses the current panel.
     */
    bool SetOptionsGap(float gap);

    /**
     * @brief Enable or disable entrance and hover transitions for the option list.
     * @param enabled True to use the platform's animation preference.
     * @details A change dismisses any open options and applies to the next popup.
     */
    void SetPopupAnimationEnabled(bool enabled);

    /**
     * @brief Change whether the dropdown can open and dismiss it when disabled.
     * @param enabled True when the trigger can accept input.
     */
    void SetEnabled(bool enabled) override;

    /**
     * @brief Read the committed selection.
     * @return Index into the current item model, or no value for the placeholder.
     */
    [[nodiscard]] std::optional<std::size_t> GetSelectedIndex() const noexcept;

    /**
     * @brief Commit a valid index or clear the selection, notifying on a change.
     * @param index Index into the current model, or no value to clear it.
     * @return True when accepted.
     */
    bool SetSelectedIndex(std::optional<std::size_t> index);

    /**
     * @brief Register a typed receiver for committed selection changes.
     * @param handler Receiver used when the semantic event is not canceled.
     */
    void SetOnSelectionChanged(SelectionHandler handler);

    /**
     * @brief Open the dropdown from an attached and laid-out trigger.
     * @return True when a nonempty item list is presented.
     */
    [[nodiscard]] bool OpenOptions();

    /**
     * @brief Dismiss the dropdown without committing the highlighted row.
     */
    void CloseOptions();

    /**
     * @brief Query whether the trigger currently owns an open dropdown.
     * @return True while the list remains attached to the host.
     */
    [[nodiscard]] bool IsOpen() const noexcept;

protected:

    /**
     * @brief Identify the native accessibility role exposed by this control.
     * @return Role reported to the native accessibility bridge.
     */
    [[nodiscard]] AccessibilityRole GetAccessibilityRole() const noexcept override {
        return AccessibilityRole::COMBO_BOX;
    }

    /**
     * @brief Populate the semantic description consumed by the platform accessibility bridge.
     * @param node Node being processed in the hierarchy.
     */
    void DescribeAccessibility(AccessibilityNode& node) const override;

    /**
     * @brief Update the accessible expanded.
     * @param expanded Expanded for accessible expanded.
     * @return True if the change to accessible expanded was accepted.
     */
    bool SetAccessibleExpanded(bool expanded) override;

    /**
     * @brief Toggle the popup after a routed click.
     */
    void Activate() override;

    /**
     * @brief Move the highlight or commit an item via the keyboard.
     * @param event Native editing or control command.
     * @return True when consumed by the dropdown.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Dismiss a keyboard-driven popup when the trigger loses logical focus.
     * @param focused New focus state.
     */
    void OnFocusChanged(bool focused) override;

private:

    /**
     * @brief Set the trigger text to the selection or placeholder.
     */
    void UpdateCaption();

    /**
     * @brief Paint the current selection and an up or down disclosure mark.
     * @param canvas Borrowed local canvas.
     * @param bounds Logical trigger bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Calculate the requested overlay size from the instance's option geometry.
     * @return Preferred size capped by the total height of the items.
     */
    [[nodiscard]] SkSize GetOptionsExtent() const noexcept;

    /**
     * @brief Rebind only old and new highlight rows and scroll when the highlight leaves view.
     * @param list Open virtual list.
     * @param index Model index to highlight.
     */
    void Highlight(ListView& list, std::size_t index);

    /**
     * @brief Commit the chosen row only if its source list is still open.
     * @param list Source popup list.
     * @param index Chosen row index.
     */
    void Choose(const ListView& list, std::size_t index);

    /**
     * @brief Current logical item labels.
     */
    std::vector<std::string> items_;

    /**
     * @brief Optional text shown before selection.
     */
    std::string placeholder_;

    /**
     * @brief Committed item identity.
     */
    std::optional<std::size_t> selected_;

    /**
     * @brief Keyboard preview while the popup is open.
     */
    std::size_t highlighted_ = 0;

    /**
     * @brief Weak link to the active list owned by the popup host.
     */
    std::weak_ptr<ListView> list_;

    /**
     * @brief Optional receiver retained across reentrant changes.
     */
    std::shared_ptr<SelectionHandler> selection_changed_;

    /**
     * @brief Logical height of a virtual option row.
     */
    float row_height_ = 27;

    /**
     * @brief Preferred logical width, with zero following the trigger.
     */
    float popup_width_ = 0;

    /**
     * @brief Logical clearance above or below the trigger.
     */
    float popup_gap_ = 0;

    /**
     * @brief Maximum logical popup height before viewport constraints.
     */
    float popup_height_ = 256;

    /**
     * @brief Themeable sRGB fill behind the rows.
     */
    SkColor popup_background_ = SK_ColorWHITE;

    /**
     * @brief Themeable option text color.
     */
    SkColor popup_text_ = SkColorSetRGB(30, 41, 59);

    /**
     * @brief Themeable fill for the highlighted option.
     */
    SkColor popup_highlight_ = SkColorSetRGB(219, 234, 254);

    /**
     * @brief Subtle boundary around the native popup without reserving layout space.
     */
    SkColor popup_border_ = 0xFFD4D7DF;

    /**
     * @brief Row hover fill while the pointer is over an option.
     */
    SkColor popup_hover_ = 0xFFC0DCFF;

    /**
     * @brief Checkmark tint for the committed choice.
     */
    SkColor popup_check_ = 0xFF244C81;

    /**
     * @brief Color of the trigger disclosure chevron.
     */
    SkColor indicator_ = SK_ColorWHITE;

    /**
     * @brief Whether the owner supplied an icon to replace the stock chevron.
     */
    bool custom_icon_ = false;

    /**
     * @brief Whether the popup entrance and row hover may animate.
     */
    bool popup_animation_enabled_ = true;
};

}

#endif
