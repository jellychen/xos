/**
 * @file date-picker.h
 * @brief Defines a date field that opens a reusable calendar popup.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_DATE_PICKER_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_DATE_PICKER_H

#include "calendar.h"

#include <utility>

namespace XOS::UI {

class Button;

namespace Detail {
class DatePickerEditor;
}

/**
 * @brief Edits a civil date or inclusive date interval using an anchored calendar.
 */
class DatePicker final : public ElementGroup {
public:

    /**
     * @brief Shape of the value confirmed by the calendar and editor.
     */
    enum class SelectionMode {
        /**
         * @brief One civil date.
         */
        SINGLE,

        /**
         * @brief Two inclusive endpoints committed together.
         */
        RANGE,
    };

    /**
     * @brief Inclusive pair of dates in ascending order.
     */
    using DateRange = std::pair<CalendarView::Date, CalendarView::Date>;

    /**
     * @brief Create an empty field with a localized prompt.
     */
    DatePicker();

    /**
     * @brief Create an empty field in the specified selection mode.
     * @param mode Whether to select a date or interval.
     */
    explicit DatePicker(SelectionMode mode);

    /**
     * @brief Disconnect callbacks before releasing internal views.
     */
    ~DatePicker() override;

    /**
     * @brief Apply date, range, prompt or calendar appearance attributes.
     * @param name Declarative property name.
     * @param value Property token or localized text.
     * @return True when accepted.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Change whether the field can open and dismiss an open calendar when disabled.
     * @param enabled Whether input is accepted.
     */
    void SetEnabled(bool enabled) override;

    /**
     * @brief Switch between direct text editing and calendar-only input.
     * @param readOnly True to disable typing and keep calendar selection.
     */
    void SetInputReadOnly(bool readOnly);

    /**
     * @brief Show or hide the clear affordance for a nonempty value.
     * @param allowClear Whether to offer a clear action.
     */
    void SetAllowClear(bool allowClear);

    /**
     * @brief Change both inclusive date limits together.
     * @param minimum First selectable date.
     * @param maximum Last selectable date.
     * @return True when both limits are valid and ordered.
     */
    bool SetRange(CalendarView::Date minimum, CalendarView::Date maximum);

    /**
     * @brief Replace individually disabled dates, clearing a conflicting value.
     * @param dates Owned valid dates in any order.
     * @return True when the new set was accepted.
     */
    bool SetDisabledDates(std::vector<CalendarView::Date> dates);

    /**
     * @brief Change the calendar's preferred size, including while the popup is open.
     * @param size Logical extent. Zero width follows the trigger's width.
     * @return True for finite dimensions with a positive height and nonnegative width.
     */
    bool SetCalendarSize(SkSize size);

    /**
     * @brief Commit or clear a date and emit date-changed when the value changes.
     * @param date Eligible Gregorian date or no value.
     * @return True when the value is accepted.
     */
    bool SetDate(std::optional<CalendarView::Date> date);

    /**
     * @brief Read the field's committed date.
     * @return Selected date or empty state.
     */
    [[nodiscard]] std::optional<CalendarView::Date> GetDate() const noexcept;

    /**
     * @brief Commit both endpoints in range mode, or clear the complete range.
     * @param dates Ordered selectable endpoints, or no value. Disabled days inside are allowed.
     * @return True in range mode when the value was accepted. Changes emit date-range-changed.
     */
    bool SetDates(std::optional<DateRange> dates);

    /**
     * @brief Read the field's committed endpoints in range mode.
     * @return Complete interval, or no value when empty or in single-date mode.
     */
    [[nodiscard]] std::optional<DateRange> GetDates() const noexcept;

    /**
     * @brief Read the localized presentation of the committed date.
     * @return Borrowed caption, valid until the date or prompt changes.
     */
    [[nodiscard]] std::string_view GetText() const noexcept;

    /**
     * @brief Open the calendar and move focus into its keyboard grid.
     * @return True when the attached field has an open calendar.
     */
    [[nodiscard]] bool OpenCalendar();

    /**
     * @brief Dismiss the calendar and restore the field's focus when appropriate.
     */
    void CloseCalendar();

    /**
     * @brief Inspect popup ownership.
     * @return True while this field owns the host's popup.
     */
    [[nodiscard]] bool IsOpen() const noexcept;

private:

    friend class Detail::DatePickerEditor;

    /**
     * @brief Preserve the field's internal composition.
     * @param index Requested insertion index.
     * @param child Requested extra child.
     * @return False because the date picker owns its parts.
     */
    bool InsertChild(std::size_t index, std::shared_ptr<Element> child) override;

    /**
     * @brief Keep the editor and calendar trigger in layout order.
     * @param from Current child index.
     * @param to Requested destination.
     * @return False because the field owns its parts.
     */
    bool MoveChild(std::size_t from, std::size_t to) override;

    /**
     * @brief Prevent removal of the editor or trigger.
     * @param child Requested view to remove.
     * @return Empty because the picker owns its parts.
     */
    std::shared_ptr<Element> RemoveChild(const Element& child) override;

    /**
     * @brief Bind the trigger after the composite has shared ownership.
     */
    void OnLayout() override;

    /**
     * @brief Forward field and trigger focus to the single editor tab stop.
     * @return Borrowed internal editor when the field is enabled.
     */
    Element* GetProgrammaticFocusTarget() noexcept override;

    /**
     * @brief Indicate whether the field allows direct text editing.
     * @return True while typing, selection and native input are enabled.
     */
    [[nodiscard]] bool CanEdit() const noexcept;

    /**
     * @brief Run the calendar trigger after routed click listeners allow it.
     * @return True when the click was consumed.
     */
    bool ActivateCalendar();

    /**
     * @brief Update clear visibility without changing the committed date.
     */
    void RefreshClearButton();

    /**
     * @brief Confirm a valid text draft or mark an invalid draft.
     * @param revertInvalid True when focus loss should restore an invalid draft.
     */
    void CommitDraft(bool revertInvalid);

    /**
     * @brief Paint the default disclosure indicator in the trigger's hit bounds.
     * @param canvas Borrowed local canvas.
     * @param bounds Picker bounds in logical pixels.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Resolve the composite's normal, focused or invalid border.
     * @return Current outline style.
     */
    [[nodiscard]] Detail::PaintBorderStyle GetPaintBorder() const noexcept override;

    /**
     * @brief Match the selection and pending calendar state to the latest date constraints.
     */
    void ValidateSelection();

    /**
     * @brief Validate and store a complete selection, then refresh the editor and calendar.
     * @param value Inclusive endpoints, identical in single mode, or empty to clear.
     * @return True for an accepted value.
     */
    bool SetSelection(std::optional<DateRange> value);

    /**
     * @brief Start or finish a popup selection without publishing partial values.
     * @param date Eligible civil date activated by the user.
     */
    void ChooseDate(CalendarView::Date date);

    /**
     * @brief Parse and commit a complete XML value or edit draft.
     * @param text Canonical single ISO date, interval separated by a pipe, or empty to clear.
     * @return True if the selection was accepted.
     */
    bool CommitText(std::string_view text);

    /**
     * @brief Serialize the field's committed value for editing and events.
     * @return Canonical ISO value with a pipe between interval endpoints.
     */
    [[nodiscard]] std::string SerializeSelection() const;

    /**
     * @brief Check whether two endpoints form this instance's value.
     * @return True when the field uses interval selection.
     */
    [[nodiscard]] bool IsRange() const noexcept;

    /**
     * @brief Format the field's current value using the active display locale.
     */
    void RefreshCaption();

    /**
     * @brief Native text editor occupying the flexible portion of the control.
     */
    std::shared_ptr<Detail::DatePickerEditor> editor_;

    /**
     * @brief Optional clear action inserted between the editor and calendar trigger.
     */
    std::shared_ptr<Button> clear_;

    /**
     * @brief Calendar button that shares the editor's focus.
     */
    std::shared_ptr<Button> trigger_;

    /**
     * @brief Reusable month grid and range validation owner.
     */
    std::shared_ptr<CalendarView> calendar_;

    /**
     * @brief Requested calendar popup dimensions before viewport clipping.
     */
    SkSize calendar_size_ = CalendarView::PreferredSize();

    /**
     * @brief Clearance between the field and the calendar popup in logical pixels.
     */
    float calendar_gap_ = 0;

    /**
     * @brief Tint of the default disclosure indicator.
     */
    SkColor indicator_color_ = 0xFF475569;

    /**
     * @brief Logical icon box used by the default disclosure indicator.
     */
    float indicator_size_ = 16;

    /**
     * @brief Whether a supplied icon takes over the disclosure artwork.
     */
    bool custom_icon_ = false;

    /**
     * @brief Value last committed to the field. Single mode uses an identical pair.
     */
    std::optional<DateRange> selected_;

    /**
     * @brief First endpoint chosen in the current popup before a complete selection.
     */
    std::optional<CalendarView::Date> first_choice_;

    /**
     * @brief Immutable value shape selected when constructing the field.
     */
    const SelectionMode mode_;

    /**
     * @brief Prompt displayed when the field has no date.
     */
    std::string placeholder_;

    /**
     * @brief Localized caption of the committed date or of the empty value.
     */
    std::string caption_;

    /**
     * @brief Uncommitted draft rejected by the range or syntax rules.
     */
    std::string rejected_draft_;

    /**
     * @brief Color of the border around a rejected draft.
     */
    SkColor error_color_ = SkColorSetRGB(185, 28, 28);

    /**
     * @brief Ring shown around the complete field when its editor has focus.
     */
    SkColor focus_ring_color_ = SkColorSetRGB(37, 99, 235);

    /**
     * @brief Whether the editor owns logical keyboard focus.
     */
    bool focused_ = false;

    /**
     * @brief Whether only the calendar can change the date.
     */
    bool input_read_only_ = false;

    /**
     * @brief Whether a committed value can be cleared with the field button.
     */
    bool allow_clear_ = true;

    /**
     * @brief Whether the layout bound a weak trigger callback.
     */
    bool trigger_bound_ = false;

    /**
     * @brief Whether the calendar already has its weakly owned selection listener.
     */
    bool listening_ = false;
};

}

#endif
