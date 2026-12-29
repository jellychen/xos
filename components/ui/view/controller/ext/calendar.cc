/**
 * @file calendar.cc
 * @brief Lays out a reusable month grid with Yoga and routes date input through the view host.
 */

#include "calendar.h"

#include "../basic/label.h"
#include "../../attr/attributes.h"
#include "../../../intl/localization-manager.h"
#include "../../../renderer/text/text-layout.h"
#include "../../../renderer/control-glyph.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kTextAlignAttribute[]     = "text-align";
constexpr char kFontWeightAttribute[]    = "font-weight";
constexpr char kDateAttribute[]          = "date";
constexpr char kMinimumDateAttribute[]   = "minimum-date";
constexpr char kMaximumDateAttribute[]   = "maximum-date";
constexpr char kDisabledDatesAttribute[] = "disabled-dates";
constexpr char kFirstWeekdayAttribute[]  = "first-weekday";
constexpr char kEnabledAttribute[]       = "enabled";
constexpr char kFontFamilyAttribute[]    = "font-family";
constexpr char kFontSizeAttribute[]      = "font-size";
constexpr char kFontStyleAttribute[]     = "font-style";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kCenter[]            = "center";
constexpr char kTextColor[]         = "text-color";
constexpr char kMutedColor[]        = "muted-color";
constexpr char kAccentColor[]       = "accent-color";
constexpr char kRangeColor[]        = "range-color";
constexpr char kSelectedTextColor[] = "selected-text-color";
constexpr char kYear[]              = "year";
constexpr char kMonth[]             = "month";
constexpr char kEmptyText[]         = "";

/**
 * @brief Localization keys and layout element identifiers.
 */
constexpr char kCalendarFirstWeekdayKey[] = "calendar.first-weekday";
constexpr char kCalendarMonthTitleKey[]   = "calendar.month-title";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefaultFontWeight[] = "600";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kDateChangedEvent[]  = "date-changed";
constexpr char kDateSelectedEvent[] = "date-selected";

using namespace std::chrono;

/**
 * @brief Negative hit identity reserved for the previous-month button.
 */
constexpr int kPrevious = -1;

/**
 * @brief Negative hit identity reserved for the next-month button.
 */
constexpr int kNext = -2;

/**
 * @brief Weekday translation keys and English fallbacks in Sunday-first order.
 */
constexpr std::pair<std::string_view, std::string_view> kWeekdayText[]{
    {"calendar.weekday.sun", "Sun"},
    {"calendar.weekday.mon", "Mon"},
    {"calendar.weekday.tue", "Tue"},
    {"calendar.weekday.wed", "Wed"},
    {"calendar.weekday.thu", "Thu"},
    {"calendar.weekday.fri", "Fri"},
    {"calendar.weekday.sat", "Sat"},
};

/**
 * @brief Parse the weekday index used by XML and the active language.
 * @param value One ASCII digit in Sunday-first order.
 * @return Weekday index, or empty when invalid.
 */
std::optional<unsigned> ParseWeekday(std::string_view value) noexcept {
    if (value.size() != 1 || value.front() < '0' || value.front() > '6') {
        return {};
    }
    return static_cast<unsigned>(value.front() - '0');
}

/**
 * @brief Build a row that proportionally shares available vertical space.
 * @param weight Relative row height in the calendar.
 * @return Detached row ready to receive cells.
 */
std::shared_ptr<ElementGroup> MakeCalendarRow(float weight) {
    auto row = std::make_shared<ElementGroup>();
    row->EditLayout([=](YGNodeRef node) {
        YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow);
        YGNodeStyleSetFlexBasis(node, 0);
        YGNodeStyleSetFlexGrow(node, weight);
        YGNodeStyleSetGap(node, YGGutterColumn, 2);
    });
    return row;
}

/**
 * @brief Make a centered text cell that participates in the row's proportional layout.
 * @param row Destination row.
 * @param weight Relative column width.
 * @return Attached passive label.
 */
std::shared_ptr<Label> MakeCalendarCell(ElementGroup& row, float weight = 1.f) {
    auto label = std::make_shared<Label>();
    label->SetAttribute(kTextAlignAttribute, kCenter);

    /*
     * The calendar paints selection and focus behind the passive rectangular text cells.
     * Its outer clip already contains the grid, including overflow at compact sizes.
     */
    label->EditLayout([=](YGNodeRef node) {
        YGNodeStyleSetFlexBasis(node, 0);
        YGNodeStyleSetFlexGrow(node, weight);
    });
    row.AddChild(label);
    return label;
}

/**
 * @brief Test a label using its row's Yoga position in the calendar.
 * @param row Parent row in the calendar.
 * @param label Label in that calendar row.
 * @param point Calendar-local coordinate.
 * @return True inside the laid-out cell.
 */
bool HitCalendarCell(const Element& row, const Label& label, SkPoint point) noexcept {
    const auto bounds = row.GetBounds();
    return label.GetBounds().contains(point.x() - bounds.left(), point.y() - bounds.top());
}

}

/**
 * @brief Build six reusable weeks and a month header with an empty committed selection.
 */
CalendarView::CalendarView() : active_(Detail::LocalCivilDate()), today_(active_) {
    const auto& language = LocalizationManager::GetInstance();
    if (const auto first = language.Format(kCalendarFirstWeekdayKey)) {
        first_weekday_ = ParseWeekday(*first).value_or(first_weekday_);
    }
    const auto preferred = PreferredSize();
    EditLayout([=](YGNodeRef node) {
        YGNodeStyleSetWidth(node, preferred.width());
        YGNodeStyleSetHeight(node, preferred.height());
        YGNodeStyleSetPadding(node, YGEdgeAll, 6);
        YGNodeStyleSetGap(node, YGGutterRow, 2);
    });
    SetBackground(SK_ColorWHITE);
    SetCornerRadius(8);
    SetClipToOutline(true);
}

/**
 * @brief Allocate the month grid only when it first participates in visible layout.
 */
void CalendarView::MakeCells() {
    auto header = MakeCalendarRow(1.18f);
    previous_   = MakeCalendarCell(*header);
    heading_    = MakeCalendarCell(*header, 5);
    next_       = MakeCalendarCell(*header);
    heading_->SetAttribute(kFontWeightAttribute, kDefaultFontWeight);
    ElementGroup::InsertChild(GetChildren().size(), std::move(header));
    auto weekdays = MakeCalendarRow(.8f);
    for (auto& label : weekdays_) {
        label = MakeCalendarCell(*weekdays);
    }
    ElementGroup::InsertChild(GetChildren().size(), std::move(weekdays));

    /*
     * The same forty-two labels are rebound as the displayed month changes.
     */
    for (std::size_t week = 0; week < 6; ++week) {
        auto row = MakeCalendarRow(1);
        for (std::size_t weekday = 0; weekday < weekdays_.size(); ++weekday) {
            days_[week * weekdays_.size() + weekday] = MakeCalendarCell(*row);
        }
        ElementGroup::InsertChild(GetChildren().size(), std::move(row));
    }
    for (const auto& [name, value] : pending_typography_) {
        ApplyTypography(name, value);
    }
    pending_typography_.clear();
    RefreshCells();
}

/**
 * @brief Apply an ISO date, weekday, interaction or typography token.
 * @param name Declarative property name.
 * @param value Property value.
 * @return True for a valid configuration.
 */
bool CalendarView::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kDateAttribute || name == kMinimumDateAttribute || name == kMaximumDateAttribute) {
        if (name == kDateAttribute && value.empty()) {
            return SetDate({});
        }
        const auto date = Detail::ParseCivilDate(value);
        if (!date) {
            return false;
        }
        if (name == kDateAttribute) {
            return SetDate(*date);
        }
        return name == kMinimumDateAttribute ? SetRange(*date, maximum_)
                                             : SetRange(minimum_, *date);
    }
    if (name == kDisabledDatesAttribute) {
        std::vector<Date> disabled;
        if (!value.empty()) {
            /*
             * A trailing separator is rejected just like any other empty date token.
             */
            for (;;) {
                const auto separator = value.find('|');
                const auto date      = Detail::ParseCivilDate(value.substr(0, separator));
                if (!date) {
                    return false;
                }
                disabled.push_back(*date);
                if (separator == std::string_view::npos) {
                    break;
                }
                value.remove_prefix(separator + 1);
            }
        }
        return SetDisabledDates(std::move(disabled));
    }
    if (name == kFirstWeekdayAttribute) {
        const auto weekday = ParseWeekday(value);
        if (!weekday) {
            return false;
        }
        first_weekday_ = *weekday;
        RefreshCells();
        return true;
    }
    if (name == kEnabledAttribute) {
        const auto enabled = Detail::ParseBoolean(value);
        if (!enabled) {
            return false;
        }
        const auto keepAlive = weak_from_this().lock();
        Element::SetEnabled(*enabled);
        pressed_.reset();
        RefreshCells();
        return true;
    }
    for (const auto& [property, target] : {
             std::pair<std::string_view, SkColor*>{        kTextColor,          &text_color_},
             {       kMutedColor,         &muted_color_},
             {      kAccentColor,        &accent_color_},
             {       kRangeColor,         &range_color_},
             {kSelectedTextColor, &selected_text_color_}
    }) {
        if (name == property) {
            if (auto color = Detail::ParseColor(value)) {
                *target = *color;
                RefreshCells();
                return true;
            }
            return false;
        }
    }
    if (name == kFontFamilyAttribute || name == kFontSizeAttribute ||
        name == kFontWeightAttribute || name == kFontStyleAttribute) {
        std::unique_ptr<Detail::TextAppearance> appearance;
        const auto size = name == kFontSizeAttribute ? Detail::ParseNumber(value) : std::nullopt;
        if (name == kFontSizeAttribute
                ? !size || *size <= 0
                : !Detail::SetTextAppearance(appearance, name, value).value_or(false)) {
            return false;
        }
        if (heading_) {
            ApplyTypography(name, value);
        } else {
            pending_typography_.insert_or_assign(std::string(name), std::string(value));
        }
        return true;
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Replace both limits before notifying listeners of an excluded date.
 * @param minimum First eligible Gregorian date.
 * @param maximum Last eligible Gregorian date.
 * @return True for an ordered and valid range.
 */
bool CalendarView::SetRange(Date minimum, Date maximum) {
    if (!Detail::IsCivilDate(minimum) || !Detail::IsCivilDate(maximum) || maximum < minimum) {
        return false;
    }
    minimum_ = minimum;
    maximum_ = maximum;
    if (selected_ && !Contains(*selected_)) {
        return SetDate({});
    }
    active_ = std::clamp(active_, minimum_, maximum_);
    pressed_.reset();
    RefreshCells();
    return true;
}

/**
 * @brief Validate the new disabled set before changing selection or style.
 * @param dates Candidate dates to disable.
 * @return True when the new set was accepted.
 */
bool CalendarView::SetDisabledDates(std::vector<Date> dates) {
    if (!std::ranges::all_of(dates, Detail::IsCivilDate)) {
        return false;
    }
    std::ranges::sort(dates);
    dates.erase(std::unique(dates.begin(), dates.end()), dates.end());
    disabled_dates_ = std::move(dates);
    if (selected_ && !CanSelect(*selected_)) {
        return SetDate({});
    }
    pressed_.reset();
    RefreshCells();
    return true;
}

/**
 * @brief Synchronize the active date, today marker and committed value.
 * @param date Eligible selection, or empty to clear it and show today.
 * @return True when accepted.
 */
bool CalendarView::SetDate(std::optional<Date> date) {
    if (date && !CanSelect(*date)) {
        return false;
    }
    const bool changed = selected_ != date;
    selected_          = date;
    ResetCursor(date);
    if (changed) {
        EmitEvent(kDateChangedEvent, date ? Detail::FormatCivilDate(*date) : std::string{});
    }
    return true;
}

/**
 * @brief Read the selected date.
 * @return Committed value, or empty before selection.
 */
std::optional<CalendarView::Date> CalendarView::GetDate() const noexcept {
    return selected_;
}

/**
 * @brief Report the month currently being browsed.
 * @return Active year and month.
 */
std::chrono::year_month CalendarView::GetDisplayedMonth() const noexcept {
    return active_.year() / active_.month();
}

/**
 * @brief Return the nominal room for the eight rows in logical pixels.
 * @return Preferred calendar size.
 */
SkSize CalendarView::PreferredSize() noexcept {
    return SkSize::Make(300, 306);
}

/**
 * @brief Protect the private calendar composition.
 * @param index Unused insertion index.
 * @param child Unused child.
 * @return False because callers configure cells through the calendar.
 */
bool CalendarView::InsertChild(std::size_t, std::shared_ptr<Element>) {
    return false;
}

/**
 * @brief Prevent reordering of the internal rows.
 * @param from Unused source index.
 * @param to Unused destination index.
 * @return False because the grid ordering is fixed.
 */
bool CalendarView::MoveChild(std::size_t, std::size_t) {
    return false;
}

/**
 * @brief Keep all internal rows attached.
 * @param child Unused child.
 * @return Empty because callers cannot remove calendar cells.
 */
std::shared_ptr<Element> CalendarView::RemoveChild(const Element&) {
    return {};
}

/**
 * @brief Create the passive header and grid once, before measuring the rows.
 */
void CalendarView::OnLayout() {
    if (!previous_) {
        MakeCells();
    }
}

/**
 * @brief Make the calendar a single focus target.
 * @return True when enabled.
 */
bool CalendarView::AcceptsFocus() const noexcept {
    return IsEnabled();
}

/**
 * @brief Update the visible keyboard cursor after a focus change.
 * @param focused Whether the calendar now owns focus.
 */
void CalendarView::OnFocusChanged(bool focused) {
    focused_ = focused;
    if (!focused) {
        pressed_.reset();
    }
    RefreshDayAppearance();
}

/**
 * @brief Resolve directional and activation commands against the current month.
 * @param event Portable text command.
 * @return True when handled.
 */
bool CalendarView::OnTextInput(const TextInputEvent& event) {
    if (!IsEnabled() || event.type_ != TextInputEvent::Type::COMMAND) {
        return false;
    }
    const auto day     = sys_days(active_);
    const auto month   = GetDisplayedMonth();
    const int  forward = GetWritingDirection() == YGDirectionRTL ? -1 : 1;
    switch (event.command_) {
    case TextCommand::LEFT:  Browse(Date(day - days(forward))); break;
    case TextCommand::RIGHT: Browse(Date(day + days(forward))); break;
    case TextCommand::UP:
    case TextCommand::DOWN:  {
        const int direction = event.command_ == TextCommand::UP ? -1 : 1;
        if (event.extend_) {
            BrowseMonth(direction);
        } else {
            Browse(Date(day + days(7 * direction)));
        }
        break;
    }
    case TextCommand::HOME:     Browse(month / 1); break;
    case TextCommand::END:      Browse(Date(month / last)); break;
    case TextCommand::ENTER:
    case TextCommand::ACTIVATE: Choose(active_); break;
    default:                    return false;
    }
    return true;
}

/**
 * @brief Enable region-aware cursor selection for this control.
 * @return Default cursor for this control.
 */
CursorKind CalendarView::GetDefaultCursorKind() const noexcept {
    return CursorKind::ARROW;
}

/**
 * @brief Match the cursor to the active area or retained gesture.
 * @param position Pointer in local logical pixels.
 * @param captured True while this control owns the gesture.
 * @return Preferred native cursor, or AUTO outside the interactive area.
 */
CursorKind CalendarView::GetDefaultCursorKindAt(SkPoint position, bool captured) const noexcept {
    const bool actionable = captured ? pressed_.has_value() : FindAction(position).has_value();
    return actionable ? CursorKind::POINTER : CursorKind::AUTO;
}

/**
 * @brief Keep pointer capture until the original eligible cell is released.
 * @param event Calendar-local pointer input.
 * @return True while a press belongs to this calendar.
 */
bool CalendarView::OnPointer(const PointerEvent& event) {
    if (!IsEnabled() || event.type_ == PointerEvent::Type::CANCEL) {
        const bool captured = std::exchange(pressed_, {}).has_value();
        OnPointerLeave();
        return captured;
    }
    const auto hit = FindAction(SkPoint::Make(event.x_, event.y_));
    if (std::exchange(hover_action_, hit) != hit) {
        Invalidate();
    }
    if (event.type_ == PointerEvent::Type::MOVE && range_start_ && !range_end_) {
        const auto candidate =
            hit && *hit >= 0 ? std::optional(Date(first_cell_ + days(*hit))) : std::nullopt;
        if (std::exchange(hovered_date_, candidate) != candidate) {
            RefreshDayAppearance();
        }
    }
    if (event.type_ == PointerEvent::Type::DOWN) {
        pressed_ = hit;
        if (pressed_) {
            Invalidate();
        }
        return pressed_.has_value();
    }
    if (event.type_ == PointerEvent::Type::UP) {
        if (const auto pressed = std::exchange(pressed_, {})) {
            Invalidate();
            if (pressed == hit) {
                if (*pressed < 0) {
                    BrowseMonth(*pressed == kPrevious ? -1 : 1);
                } else {
                    Choose(Date(first_cell_ + days(*pressed)));
                }
            }
            return true;
        }
    }
    return pressed_.has_value();
}

/**
 * @brief Clear transient hover feedback when the pointer leaves.
 */
void CalendarView::OnPointerLeave() noexcept {
    const bool changed = std::exchange(hover_action_, {}).has_value();
    if (std::exchange(hovered_date_, {}).has_value()) {
        RefreshDayAppearance();
    } else if (changed) {
        Invalidate();
    }
}

/**
 * @brief Check month navigation and day hits against the active date range.
 * @param point Calendar-local position.
 * @return Active cell identity or no action.
 */
std::optional<int> CalendarView::FindAction(SkPoint point) const noexcept {
    const auto rows = GetChildren();
    if (rows.empty()) {
        return {};
    }
    const auto month = GetDisplayedMonth();
    if (month > minimum_.year() / minimum_.month() &&
        HitCalendarCell(*rows[0], *previous_, point)) {
        return kPrevious;
    }
    if (month < maximum_.year() / maximum_.month() && HitCalendarCell(*rows[0], *next_, point)) {
        return kNext;
    }
    for (std::size_t week = 0; week < days_.size() / weekdays_.size(); ++week) {
        const auto& row = *rows[2 + week];
        if (!row.GetBounds().contains(point.x(), point.y())) {
            continue;
        }
        const auto first = week * weekdays_.size();
        for (std::size_t index = first; index < first + weekdays_.size(); ++index) {
            if (HitCalendarCell(row, *days_[index], point)) {
                return CanSelect(Date(first_cell_ + days(index))) ? std::optional(int(index))
                                                                  : std::nullopt;
            }
        }
        break;
    }
    return {};
}

/**
 * @brief Apply a navigation cursor without committing the new date.
 * @param date Candidate date in or adjacent to the active range.
 */
void CalendarView::Browse(Date date) {
    const auto target        = std::clamp(date, minimum_, maximum_);
    const auto previousMonth = GetDisplayedMonth();
    const bool moved         = std::exchange(active_, target) != target;
    if (moved || hovered_date_) {
        hovered_date_.reset();
        pressed_.reset();
        if (previousMonth != GetDisplayedMonth()) {
            RefreshCells();
        } else {
            RefreshDayAppearance();
        }
    }
}

/**
 * @brief Preserve the current day of month, capped at the new month's length.
 * @param delta Signed displacement in months.
 */
void CalendarView::BrowseMonth(int delta) {
    const auto month = GetDisplayedMonth() + months(delta);
    Browse(month / std::min(active_.day(), (month / last).day()));
}

/**
 * @brief Reset month navigation while leaving the display's committed value intact.
 * @param date Initial date, or empty for the current local date.
 */
void CalendarView::ResetCursor(std::optional<Date> date) {
    today_  = Detail::LocalCivilDate();
    active_ = std::clamp(date.value_or(today_), minimum_, maximum_);
    hovered_date_.reset();
    pressed_.reset();
    RefreshCells();
}

/**
 * @brief Install committed or draft endpoints independent of the normal date value.
 * @param first Existing range start or first choice.
 * @param last Existing range end, or empty while choosing an end.
 */
void CalendarView::SetHighlightedRange(std::optional<Date> first, std::optional<Date> last) {
    range_start_ = first;
    range_end_   = last;
    hovered_date_.reset();
    RefreshDayAppearance();
}

/**
 * @brief Confirm a day, including when a user deliberately chooses the same value.
 * @param date Eligible day.
 */
void CalendarView::Choose(Date date) {
    if (!CanSelect(date)) {
        return;
    }
    if (!commit_on_activation_) {
        Browse(date);
        EmitEvent(kDateSelectedEvent, Detail::FormatCivilDate(date));
    } else if (SetDate(date) && selected_ == date) {
        EmitEvent(kDateSelectedEvent, Detail::FormatCivilDate(date));
    }
}

/**
 * @brief Check supported Gregorian bounds and the instance's selectable range.
 * @param date Candidate date.
 * @return True if the day can be committed.
 */
bool CalendarView::Contains(Date date) const noexcept {
    return Detail::IsCivilDate(date) && date >= minimum_ && date <= maximum_;
}

/**
 * @brief Check the disabled-date set after validating the current range.
 * @param date Candidate date.
 * @return True for an eligible selection.
 */
bool CalendarView::CanSelect(Date date) const noexcept {
    return Contains(date) && !std::ranges::binary_search(disabled_dates_, date);
}

/**
 * @brief Forward accepted typography without creating another month grid.
 * @param name Validated font property.
 * @param value Validated font value.
 */
void CalendarView::ApplyTypography(std::string_view name, std::string_view value) {
    previous_->SetAttribute(name, value);
    heading_->SetAttribute(name, value);
    next_->SetAttribute(name, value);
    for (const auto& label : weekdays_) {
        label->SetAttribute(name, value);
    }
    for (const auto& label : days_) {
        label->SetAttribute(name, value);
    }
}

/**
 * @brief Rebind the month grid without allocating new view nodes.
 */
void CalendarView::RefreshCells() {
    if (!heading_) {
        return;
    }
    const auto month      = GetDisplayedMonth();
    const auto start      = sys_days(month / 1);
    const auto offset     = (weekday(start).c_encoding() + 7 - first_weekday_) % 7;
    first_cell_           = start - days(offset);
    const auto& language  = LocalizationManager::GetInstance();
    const auto  yearText  = std::to_string(int(month.year()));
    const auto  monthText = std::to_string(unsigned(month.month()));
    heading_->SetText(language
                          .Format(
                              kCalendarMonthTitleKey,
                              {
                                  { kYear,  yearText},
                                  {kMonth, monthText}
    })
                          .value_or(Detail::FormatCivilDate(month / 1).substr(0, 7)));
    heading_->SetTextColor(text_color_);
    hover_action_.reset();
    for (std::size_t index = 0; index < weekdays_.size(); ++index) {
        const auto& [key, fallback] = kWeekdayText[(first_weekday_ + index) % weekdays_.size()];
        weekdays_[index]->SetText(language.Format(key).value_or(std::string(fallback)));
        weekdays_[index]->SetTextColor(muted_color_);
    }
    for (std::size_t index = 0; index < days_.size(); ++index) {
        const auto date = Date(first_cell_ + days(index));
        days_[index]->SetText(
            Detail::IsCivilDate(date) ? std::to_string(unsigned(date.day())) : kEmptyText);
    }
    RefreshDayAppearance();
}

/**
 * @brief Resolve the committed or previewed start and end of the interval.
 * @return Ordered dates, or no value while a range is absent.
 */
std::optional<std::pair<CalendarView::Date, CalendarView::Date>> CalendarView::GetDisplayRange()
    const noexcept {
    if (!range_start_) {
        return {};
    }
    const auto first     = *range_start_;
    const auto candidate = hovered_date_.value_or(active_);
    const auto second    = range_end_.value_or(CanSelect(candidate) ? candidate : first);
    return std::pair(std::min(first, second), std::max(first, second));
}

/**
 * @brief Draw the range beneath the labels, using geometry shared with calendar hit testing.
 * @param canvas Calendar-local drawing destination.
 * @param bounds Logical calendar bounds.
 */
void CalendarView::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (!heading_ || bounds.isEmpty()) {
        return;
    }
    const auto rows  = GetChildren();
    const auto range = GetDisplayRange();
    const bool rtl   = GetWritingDirection() == YGDirectionRTL;
    const auto cell  = [&](std::size_t index) {
        const auto row = rows[2 + index / weekdays_.size()]->GetBounds();
        return days_[index]->GetBounds().makeOffset(row.left(), row.top());
    };
    SkPaint paint;
    paint.setAntiAlias(true);

    /*
     * Draw arrows on the same centres used by Yoga hit testing. Font fallback
     * would otherwise change their size and baseline across locales.
     */
    const auto header = rows.front()->GetBounds();
    const auto month  = GetDisplayedMonth();
    const auto arrow  = [&](const Label& label, int action, bool available) {
        const auto    rect = label.GetBounds().makeOffset(header.left(), header.top());
        const SkPoint center{rect.centerX(), rect.centerY()};
        const float   radius = std::min({12.f, rect.width() * .5f, rect.height() * .5f});
        if (radius < 5) {
            return;
        }
        const bool enabled = IsEnabled() && available;
        const bool over    = enabled && hover_action_ == action;
        if (over) {
            paint.setColor(SkColorSetA(accent_color_, pressed_ == action ? 52 : 28));
            canvas.drawCircle(center, radius, paint);
        }
        const auto color = !enabled ? SkColorSetA(muted_color_, 130)
                            : over   ? accent_color_
                                     : text_color_;
        Detail::DrawControlChevron(
            canvas, center, color, (action == kPrevious) != rtl ? 90.f : -90.f);
    };
    arrow(*previous_, kPrevious, month > minimum_.year() / minimum_.month());
    arrow(*next_, kNext, month < maximum_.year() / maximum_.month());
    if (range && range->first != range->second) {
        const auto start = sys_days(range->first);
        const auto end   = sys_days(range->second);
        paint.setColor(range_color_);

        /*
         * Lay out one continuous band per week, even when it spans adjacent months.
         */
        for (std::size_t week = 0; week < days_.size(); week += weekdays_.size()) {
            const auto weekStart = first_cell_ + days(week);
            const auto weekEnd   = weekStart + days(weekdays_.size() - 1);
            const auto first     = std::max(start, weekStart);
            const auto last      = std::min(end, weekEnd);
            if (first > last) {
                continue;
            }
            const auto a       = cell(week + static_cast<std::size_t>((first - weekStart).count()));
            const auto b       = cell(week + static_cast<std::size_t>((last - weekStart).count()));
            const auto leading = first == start ? a.centerX() : rtl ? a.right() : a.left();
            const auto trailing   = last == end ? b.centerX() : rtl ? b.left() : b.right();
            const auto halfHeight = std::min(9.f, a.height() * .36f);
            canvas.drawRoundRect(
                SkRect::MakeLTRB(
                    std::min(leading, trailing),
                    a.centerY() - halfHeight,
                    std::max(leading, trailing),
                    a.centerY() + halfHeight),
                4,
                4,
                paint);
        }
    }
    const bool showFocus = IsEnabled() && focused_ && HasActiveWindow();
    for (std::size_t index = 0; index < days_.size(); ++index) {
        const auto date       = Date(first_cell_ + days(index));
        const bool selectable = IsEnabled() && CanSelect(date);
        const bool selected =
            selectable &&
            (date == selected_ || (range && (date == range->first || date == range->second)));
        const bool active = showFocus && date == active_;
        const bool today  = selectable && date == today_;
        const bool hover  = selectable && hover_action_ == static_cast<int>(index);
        if (!selected && !active && !today && !hover) {
            continue;
        }
        const auto rect   = cell(index);
        const auto radius = std::min({12.f, rect.width() / 2 - 1, rect.height() / 2 - 1});
        if (radius <= 0) {
            continue;
        }
        const SkPoint center{rect.centerX(), rect.centerY()};
        if (hover && !selected) {
            paint.setColor(SkColorSetA(accent_color_, pressed_ == hover_action_ ? 52 : 28));
            canvas.drawCircle(center, radius, paint);
        }
        if (selected) {
            paint.setStyle(SkPaint::kFill_Style);
            paint.setColor(accent_color_);
            canvas.drawCircle(center, radius, paint);
        }
        if ((active || today) && !selected) {
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(1);
            paint.setColor(accent_color_);
            canvas.drawCircle(center, radius - .5f, paint);
            paint.setStyle(SkPaint::kFill_Style);
        }
    }
}

/**
 * @brief Update label colors from the selection without changing day hit areas.
 */
void CalendarView::RefreshDayAppearance() {
    if (!heading_) {
        return;
    }
    const auto month = GetDisplayedMonth();
    const auto range = GetDisplayRange();
    for (std::size_t index = 0; index < days_.size(); ++index) {
        const auto date       = Date(first_cell_ + days(index));
        const bool selectable = IsEnabled() && CanSelect(date);
        const bool selected =
            selectable &&
            (date == selected_ || (range && (date == range->first || date == range->second)));
        auto& label = *days_[index];
        label.SetTextColor(
            selected                                      ? selected_text_color_
            : selectable && date.month() == month.month() ? text_color_
                                                          : muted_color_);
    }
    Invalidate();
}

}
