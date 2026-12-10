/**
 * @file date-picker-editor.h
 * @brief Binds date-specific edit commands to the native text editor.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_DATE_PICKER_EDITOR_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_DATE_PICKER_EDITOR_H

#include "view/controller/basic/text-field.h"

namespace XOS::UI {

class DatePicker;

namespace Detail {

/**
 * @brief The focusable editor inside a date picker.
 */
class DatePickerEditor final : public TextField {
public:

    /**
     * @brief Set up single-line date entry.
     * @param owner Borrowed composite owner.
     */
    explicit DatePickerEditor(DatePicker& owner);

    /**
     * @brief Disconnect the editor before the composite releases it.
     */
    void ClearOwner() noexcept;

    /**
     * @brief Update the localized text drawn outside an editing session.
     * @param caption UTF-8 alternate presentation of the canonical date.
     */
    void SetCaption(std::string_view caption);

    /**
     * @brief Align caret and IME state with the composite's current input mode.
     */
    void RefreshInputMode();

    /**
     * @brief Check for a pending IME preedit before changing editing sessions.
     * @return True while marked text must stay with the editor.
     */
    [[nodiscard]] bool HasActiveComposition() const noexcept;

private:

    /**
     * @brief Include the editor in traversal only when the picker is available.
     * @return True while the owner accepts focus.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Route confirmed editing commands and leave IME transactions to TextField.
     * @param event Native or programmatic input.
     * @return True when handled by the picker or editor.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Permit selection gestures only while direct text entry is enabled.
     * @param event Editor-local pointer input.
     * @return True when the editor consumed the event.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Confirm or restore the draft when editing loses focus.
     * @param focused Whether this is the logical focus target.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Return an editable native state only while typing is available.
     * @return Live text and selection, or a disabled input context.
     */
    [[nodiscard]] TextInputState GetTextInputState() const override;

    /**
     * @brief Query this editor while its owning date picker permits text input.
     * @param query Requested text and candidate geometry.
     * @return Current editing context, or a disabled snapshot.
     */
    [[nodiscard]] TextInputState QueryTextInputState(TextInputQuery query) const override;

    /**
     * @brief Borrowed composite, cleared before destruction.
     */
    DatePicker* owner_;

    /**
     * @brief Retains logical focus even for the calendar-only field mode.
     */
    bool has_focus_ = false;

    /**
     * @brief Press captured on the field while it is in calendar-only mode.
     */
    bool calendar_press_ = false;
};

}
}

#endif
