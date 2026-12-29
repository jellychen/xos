/**
 * @file calendar.h
 * @brief Defines a localized Gregorian month view with a separate keyboard cursor and selection.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_CALENDAR_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_CALENDAR_H

#include "civil-date.h"
#include "../../base/element-group.h"

#include <array>
#include <map>
#include <utility>
#include <vector>

namespace XOS::UI {

class DatePicker;
class Label;

/**
 * @brief Displays a single month and commits date-only selections.
 * @details Arrow keys browse by day and week. Shift with up or down browses by month.
 *          Home and End browse to the ends of the month. Activation commits the active day.
 */
class CalendarView final : public ElementGroup {
public:

    /**
     * @brief Gregorian value independent of time and time zone.
     */
    using Date = std::chrono::year_month_day;

    /**
     * @brief Create a calendar showing today with an empty selection.
     */
    CalendarView();

    /**
     * @brief Configure the date range, selection, week start and appearance.
     * @param name Declarative property name.
     * @param value Date-only token or style value.
     * @return True for an accepted attribute.
     */
    bool SetAttribute(std::string_view name, std::string_view value) override;

    /**
     * @brief Change both inclusive bounds atomically, clearing a newly excluded selection.
     * @param minimum First eligible date.
     * @param maximum Last eligible date.
     * @return True when both dates are valid and ordered.
     */
    bool SetRange(Date minimum, Date maximum);

    /**
     * @brief Replace individually disabled dates and clear a conflicting selection.
     * @param dates Owned date list in any order. Duplicate dates are collapsed.
     * @return True when every entry is valid.
     */
    bool SetDisabledDates(std::vector<Date> dates);

    /**
     * @brief Commit a date and display its month, or clear the selection and browse to today.
     * @param date New date or no value. A changed selection emits date-changed with an ISO string.
     * @return True when the value is empty or within the selectable range.
     */
    bool SetDate(std::optional<Date> date);

    /**
     * @brief Read the committed date independently of the keyboard cursor.
     * @return Selected date, or no value before a choice.
     */
    [[nodiscard]] std::optional<Date> GetDate() const noexcept;

    /**
     * @brief Read the month currently shown to the user.
     * @return Year and month of the active date.
     */
    [[nodiscard]] std::chrono::year_month GetDisplayedMonth() const noexcept;

    /**
     * @brief Query the calendar's normal desktop size before viewport clipping.
     * @return Preferred extent in logical pixels.
     */
    [[nodiscard]] static SkSize PreferredSize() noexcept;

private:

    friend class DatePicker;

    /**
     * @brief Preserve the calendar's internal row structure.
     * @param index Requested insertion index.
     * @param child Requested extra child.
     * @return False because the calendar owns its composition.
     */
    bool InsertChild(std::size_t index, std::shared_ptr<Element> child) override;

    /**
     * @brief Preserve the calendar's internal row order.
     * @param from Current child index.
     * @param to Requested destination.
     * @return False because the calendar owns its composition.
     */
    bool MoveChild(std::size_t from, std::size_t to) override;

    /**
     * @brief Preserve the calendar's internal cells.
     * @param child Requested child to remove.
     * @return Empty because the calendar owns its composition.
     */
    std::shared_ptr<Element> RemoveChild(const Element& child) override;

    /**
     * @brief Match month navigation chevrons to the resolved writing direction.
     */
    void OnLayout() override;

    /**
     * @brief Treat the month grid as one keyboard tab stop.
     * @return True while input is enabled.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Mark the active day visually while the grid owns logical focus.
     * @param focused New focus state.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Paint continuous week bands and the selected or focused day markers.
     * @param canvas Borrowed calendar-local destination.
     * @param bounds Logical calendar bounds.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    /**
     * @brief Browse and commit without converting dates through local timestamps.
     * @param event Native editing or keyboard command.
     * @return True when a calendar command was consumed.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Report the default cursor used to enable region-specific hit testing.
     * @return The component's default native cursor.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKind() const noexcept override;

    /**
     * @brief Match the cursor to the interactive region and its current gesture.
     * @param position Pointer in local logical pixels.
     * @param captured True during a captured press or drag.
     * @return Native cursor, or AUTO to inherit outside the active region.
     */
    [[nodiscard]] CursorKind GetDefaultCursorKindAt(SkPoint position, bool captured)
        const noexcept override;

    /**
     * @brief Activate a cell only when the tracked press ends on the same target.
     * @param event Pointer event in calendar-local coordinates.
     * @return True for input owned by the calendar.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Clear transient hover feedback when the pointer leaves.
     */
    void OnPointerLeave() noexcept override;

    /**
     * @brief Locate an eligible day or navigation button under the pointer.
     * @param point Calendar-local logical position.
     * @return Day index, a negative navigation identity, or empty.
     */
    [[nodiscard]] std::optional<int> FindAction(SkPoint point) const noexcept;

    /**
     * @brief Move the cursor while clamping it to eligible dates.
     * @param date Candidate Gregorian date.
     */
    void Browse(Date date);

    /**
     * @brief Browse by one month while preserving the day when possible.
     * @param delta Positive or negative month displacement.
     */
    void BrowseMonth(int delta);

    /**
     * @brief Show an initial date while keeping the committed selection unchanged.
     * @param date Starting date, or today if empty.
     */
    void ResetCursor(std::optional<Date> date);

    /**
     * @brief Display a stored interval or track the second endpoint of a pending interval.
     * @param first First chosen date, or empty to clear the range.
     * @param last Second chosen date, or empty to preview the focused or hovered day.
     */
    void SetHighlightedRange(std::optional<Date> first, std::optional<Date> last);

    /**
     * @brief Resolve the ordered range including any active selection preview.
     * @return Endpoints when the interval starts on an eligible date.
     */
    [[nodiscard]] std::optional<std::pair<Date, Date>> GetDisplayRange() const noexcept;

    /**
     * @brief Commit the current cursor and emit a user-activation event.
     * @param date Eligible date activated by pointer or keyboard.
     */
    void Choose(Date date);

    /**
     * @brief Check whether a date can be selected in this instance.
     * @param date Candidate Gregorian date.
     * @return True inside the inclusive bounds.
     */
    [[nodiscard]] bool Contains(Date date) const noexcept;

    /**
     * @brief Check the inclusive range and the explicit disabled-date list.
     * @param date Candidate date.
     * @return True when the date can be committed.
     */
    [[nodiscard]] bool CanSelect(Date date) const noexcept;

    /**
     * @brief Materialize the visible calendar on its first layout.
     */
    void MakeCells();

    /**
     * @brief Apply a validated text property to the materialized grid.
     * @param name Typography property name.
     * @param value Accepted property value.
     */
    void ApplyTypography(std::string_view name, std::string_view value);

    /**
     * @brief Refresh weekday, header and day labels in their existing Yoga cells.
     */
    void RefreshCells();

    /**
     * @brief Update day colors and outlines without rebinding text or geometry.
     */
    void RefreshDayAppearance();

    /**
     * @brief First selectable day.
     */
    Date minimum_ = Detail::kFirstCivilDate;

    /**
     * @brief Last selectable day.
     */
    Date maximum_ = Detail::kLastCivilDate;

    /**
     * @brief Currently displayed keyboard date, independent of the committed value.
     */
    Date active_;

    /**
     * @brief Day marked as today, updated when the calendar is created or reopened.
     */
    Date today_;

    /**
     * @brief Committed selection or empty state.
     */
    std::optional<Date> selected_;

    /**
     * @brief First endpoint of a committed or pending range.
     */
    std::optional<Date> range_start_;

    /**
     * @brief Final endpoint of a committed range.
     */
    std::optional<Date> range_end_;

    /**
     * @brief Pointer candidate for the second endpoint.
     */
    std::optional<Date> hovered_date_;

    /**
     * @brief Sorted unique disabled dates for per-cell lookup.
     */
    std::vector<Date> disabled_dates_;

    /**
     * @brief First date painted in the six-week grid.
     */
    std::chrono::sys_days first_cell_;

    /**
     * @brief Starting weekday using Sunday as zero.
     */
    unsigned first_weekday_ = 1;

    /**
     * @brief Previous month trigger.
     */
    std::shared_ptr<Label> previous_;

    /**
     * @brief Localized month and year caption.
     */
    std::shared_ptr<Label> heading_;

    /**
     * @brief Next month trigger.
     */
    std::shared_ptr<Label> next_;

    /**
     * @brief Reusable weekday captions in writing order.
     */
    std::array<std::shared_ptr<Label>, 7> weekdays_;

    /**
     * @brief Reusable day cells in reading order.
     */
    std::array<std::shared_ptr<Label>, 42> days_;

    /**
     * @brief Typography validated before the first layout creates labels.
     */
    std::map<std::string, std::string, std::less<>> pending_typography_;

    /**
     * @brief Pressed cell or navigation identity until release or cancellation.
     */
    std::optional<int> pressed_;

    /**
     * @brief Optional hover action used by the calendar when supplied.
     */
    std::optional<int> hover_action_;

    /**
     * @brief Whether the grid has logical keyboard focus.
     */
    bool focused_ = false;

    /**
     * @brief Whether an activation writes the calendar's standalone selection.
     */
    bool commit_on_activation_ = true;

    /**
     * @brief Primary caption and in-month text color.
     */
    SkColor text_color_ = SkColorSetRGB(30, 41, 59);

    /**
     * @brief Color for headings, adjacent month dates and unavailable days.
     */
    SkColor muted_color_ = SkColorSetRGB(100, 116, 139);

    /**
     * @brief Background of the committed date and focus accent.
     */
    SkColor accent_color_ = SkColorSetRGB(37, 99, 235);

    /**
     * @brief Fill for days inside a displayed or previewed interval.
     */
    SkColor range_color_ = SkColorSetRGB(219, 234, 254);

    /**
     * @brief Text over the committed date's background.
     */
    SkColor selected_text_color_ = SK_ColorWHITE;
};

}

#endif
