/**
 * @file button.h
 * @brief Defines a clickable, text-bearing desktop button.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_BASIC_BUTTON_H
#define NXR_UI_VIEW_CONTROLLER_BASIC_BUTTON_H

#include "label.h"
#include "../../../renderer/control-glyph.h"

#include <optional>

class SkImage;

namespace XOS::UI {

class Command;

/**
 * @brief A button that activates on a primary press released within its bounds.
 */
class Button : public Label {
public:

    /**
     * @brief Toggle icon and text presentation without a persistent button outline.
     * @param enabled Borderless to apply.
     */
    void SetBorderless(bool enabled = true) {
        SetContentOnly(enabled);
    }

    /**
     * @brief Check whether the button is borderless.
     * @return True when the button is borderless.
     */
    [[nodiscard]] bool IsBorderless() const noexcept {
        return IsContentOnly();
    }

    /**
     * @brief Create a button with a desktop default style.
     * @param text Initial button caption.
     */
    explicit Button(std::string_view text = {});

    /**
     * @brief Apply enabled, button-color and inherited text or layout attributes.
     * @param name Declarative attribute name.
     * @param value Declarative value.
     * @return True if recognized and applied.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Register a handler invoked when the button activates.
     * @param callback Owned callback, or empty to clear.
     */
    void SetOnClick(std::function<void()> callback);

    /**
     * @brief Share the title, enabled and checked states of one application command.
     * @param command Command associated with this action.
     * @return True if the change to command was accepted.
     */
    bool SetCommand(std::shared_ptr<Command> command);

    /**
     * @brief Read the command.
     * @return Shared command, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<Command> GetCommand() const noexcept;

    /**
     * @brief Change whether this button accepts interaction.
     * @param enabled True to accept pointer activation.
     */
    void SetEnabled(bool enabled) override;

    /**
     * @brief Install an optional bitmap icon.
     * @param icon Shared Skia image, or null for a text-only button.
     */
    void SetIcon(sk_sp<SkImage> icon);

    /**
     * @brief Set a fixed icon size in logical pixels, or restore automatic sizing with
     * std::nullopt.
     * @param size Icon size to apply.
     * @return True if the change to icon size was accepted.
     */
    bool SetIconSize(std::optional<float> size) noexcept;

    /**
     * @brief Resolved size before clipping to the available content area.
     * @return The current icon size.
     */
    [[nodiscard]] float GetIconSize() const noexcept;

    /**
     * @brief Paint a detached icon element inside the button without giving it input focus.
     * @param icon Icon for icon view.
     */
    void SetIconView(std::unique_ptr<Element> icon);

    /**
     * @brief Parse and install an SVG icon.
     * @param source Complete SVG source text.
     * @return True when Skia loaded the icon.
     */
    [[nodiscard]] bool SetSvgIcon(std::string_view source);

protected:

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
     * @brief Provide a pointing hand over an actionable button.
     * @return POINTER when enabled, or AUTO to inherit when disabled.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Supply the normal button fill as a state animation endpoint.
     * @return Solid button fill, or empty for layered fills that need separate paints.
     */
    [[nodiscard]] std::optional<SkColor> GetBaseTransitionFill() const noexcept override;

    /**
     * @brief Measure the optional icon and the text caption as one content row.
     * @return Logical content size including the icon gap.
     */
    [[nodiscard]] SkSize MeasureContent() const override;

    /**
     * @brief Paint the button background and centered label.
     * @param canvas Borrowed Skia canvas in local coordinates.
     * @param bounds Local button rectangle.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Track a primary press across motion, release and cancellation.
     * @param event Pointer input in local coordinates.
     * @return True when the button consumes the gesture.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Include enabled buttons in keyboard focus navigation.
     * @return True for enabled controls.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Refresh the theme-configured keyboard focus ring.
     * @param focused True when the button receives keyboard input.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Activate the button from the keyboard.
     * @param event Portable editing or keyboard event.
     * @return True for an activation command.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Let compact controls retain an accessible title while drawing only an icon.
     * @param command Command associated with this action.
     */
    virtual void UpdateCommandTitle(const Command& command);

    /**
     * @brief Invoke the installed semantic action.
     */
    virtual void Activate();

    /**
     * @brief Dispatch the click and invoke its handler unless canceled by a listener.
     * @return True when listeners allowed the default action.
     */
    bool DispatchClick();

    /**
     * @brief Update the base fill used in the normal state.
     * @param color New sRGB fill color.
     */
    void SetButtonColor(SkColor color) noexcept;

    /**
     * @brief Current themeable accent color used by buttons and inherited controls.
     * @return sRGB accent color.
     */
    [[nodiscard]] SkColor GetButtonColor() const noexcept;

    /**
     * @brief Return the theme's keyboard focus indicator color.
     * @return ARGB ring color shared by button subclasses.
     */
    [[nodiscard]] SkColor GetFocusRingColor() const noexcept;

    /**
     * @brief Check whether a press is currently eligible to activate this control.
     * @return True while the captured pointer is armed.
     */
    [[nodiscard]] bool IsArmed() const noexcept;

    /**
     * @brief Sample the active fill transition for the current frame.
     * @param state State to apply.
     * @return The matching value, or no value if unavailable.
     */
    [[nodiscard]] std::optional<SkColor> ResolveTransitionFill(
        ElementStates state) const noexcept override;

private:

    struct CommandLink;

    /**
     * @brief Link to the command and its change subscription.
     */
    std::shared_ptr<CommandLink> command_;

    /**
     * @brief Refresh this control from its associated command.
     */
    void SyncCommand();

    /**
     * @brief Whether the caller supplied a custom focus outline.
     */
    bool explicit_focus_color_ = false;

    /**
     * @brief Built-in vector symbol drawn alongside the title.
     */
    Detail::ControlGlyph glyph_ = Detail::ControlGlyph::NONE;

    /**
     * @brief Owned Skia icon view hosted in the button's content rectangle.
     */
    std::unique_ptr<Element> icon_;

    /**
     * @brief Optional color override for the icon.
     */
    std::optional<SkColor> icon_color_;

    /**
     * @brief Negative means automatic. An explicit zero hides the icon.
     */
    float icon_size_ = -1;

    /**
     * @brief Spacing between icon and nonempty caption.
     */
    float icon_gap_ = 8;

    /**
     * @brief Whether the icon is anchored to the trailing edge of the content area.
     */
    bool trailing_icon_ = false;

    /**
     * @brief Retains the current semantic click callback across reentrant replacement.
     */
    std::shared_ptr<std::function<void()>> click_;

    /**
     * @brief True between a valid down and the matching release or cancellation.
     */
    bool pressed_ = false;

    /**
     * @brief Themeable background and interactive accent.
     */
    SkColor button_color_ = SkColorSetRGB(43, 101, 214);

    /**
     * @brief Optional fill while a primary press is armed.
     */
    std::optional<SkColor> pressed_color_;

    /**
     * @brief Optional fill while interaction is disabled.
     */
    std::optional<SkColor> disabled_color_;

    /**
     * @brief Color of the inset focus ring. Transparent leaves it hidden.
     */
    SkColor focus_ring_color_ = SK_ColorTRANSPARENT;

    /**
     * @brief Logical thickness of the inset focus ring.
     */
    float focus_ring_width_ = 2;

    /**
     * @brief True while the native pointer remains within a captured button press.
     */
    bool armed_ = false;

    /**
     * @brief True while keyboard focus is in this button.
     */
    bool focused_ = false;
};

}

#endif
