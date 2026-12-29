/**
 * @file date-picker.cc
 * @brief Connects the date field to the host's anchored popup and shared Gregorian calendar.
 */

#include "date-picker.h"

#include "../basic/button.h"
#include "date-picker-editor.h"
#include "../../attr/attributes.h"
#include "../../../intl/localization-manager.h"
#include "../../../renderer/paint-border-style.h"
#include "../../../renderer/control-glyph.h"
#include "../../x/popup.h"

#include "include/core/SkCanvas.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Localization keys and layout element identifiers.
 */
constexpr char kCalendarDateLabelKey[]        = "calendar.date-label";
constexpr char kCalendarRangePlaceholderKey[] = "calendar.range-placeholder";
constexpr char kCalendarPlaceholderKey[]      = "calendar.placeholder";
constexpr char kCalendarRangeLabelKey[]       = "calendar.range-label";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kYear[]                = "year";
constexpr char kMonth[]               = "month";
constexpr char kDay[]                 = "day";
constexpr char kChooseDateRangeText[] = "Choose date range";
constexpr char kChooseDateText[]      = "Choose date";
constexpr char kMutedColor[]          = "muted-color";
constexpr char kRangeColor[]          = "range-color";
constexpr char kSelectedTextColor[]   = "selected-text-color";
constexpr char kCalendarPrefix[]      = "calendar-";
constexpr char kStart[]               = "start";
constexpr char kEnd[]                 = "end";
constexpr char kDateRangeSeparator[]  = " – ";

/**
 * @brief Declarative property names.
 */
constexpr char kPlaceholderAttribute[]       = "placeholder";
constexpr char kButtonColorAttribute[]       = "button-color";
constexpr char kTextColorAttribute[]         = "text-color";
constexpr char kDateAttribute[]              = "date";
constexpr char kDateRangeAttribute[]         = "date-range";
constexpr char kMinimumDateAttribute[]       = "minimum-date";
constexpr char kMaximumDateAttribute[]       = "maximum-date";
constexpr char kDisabledDatesAttribute[]     = "disabled-dates";
constexpr char kFirstWeekdayAttribute[]      = "first-weekday";
constexpr char kCalendarWidthAttribute[]     = "calendar-width";
constexpr char kCalendarHeightAttribute[]    = "calendar-height";
constexpr char kCalendarGapAttribute[]       = "calendar-gap";
constexpr char kEnabledAttribute[]           = "enabled";
constexpr char kInputReadOnlyAttribute[]     = "input-read-only";
constexpr char kReadOnlyAttribute[]          = "read-only";
constexpr char kAllowClearAttribute[]        = "allow-clear";
constexpr char kClearColorAttribute[]        = "clear-color";
constexpr char kErrorColorAttribute[]        = "error-color";
constexpr char kBackgroundAttribute[]        = "background";
constexpr char kFocusRingColorAttribute[]    = "focus-ring-color";
constexpr char kIndicatorColorAttribute[]    = "indicator-color";
constexpr char kPlaceholderColorAttribute[]  = "placeholder-color";
constexpr char kAccentColorAttribute[]       = "accent-color";
constexpr char kFontFamilyAttribute[]        = "font-family";
constexpr char kFontWeightAttribute[]        = "font-weight";
constexpr char kFontStyleAttribute[]         = "font-style";
constexpr char kFontSizeAttribute[]          = "font-size";
constexpr char kTextVerticalAlignAttribute[] = "text-vertical-align";
constexpr char kSvgIconAttribute[]           = "svg-icon";
constexpr char kIconSrcAttribute[]           = "icon-src";
constexpr char kSvgIconSrcAttribute[]        = "svg-icon-src";
constexpr char kIconSizeAttribute[]          = "icon-size";
constexpr char kIconGapAttribute[]           = "icon-gap";
constexpr char kPressedColorAttribute[]      = "pressed-color";
constexpr char kDisabledColorAttribute[]     = "disabled-color";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefaultButtonColor[] = "#00000000";
constexpr char kBorderWidth[]        = "border-width";
constexpr char kBorderColor[]        = "border-color";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kDateSelectedEvent[]          = "date-selected";
constexpr char kClearEvent[]                 = "clear";
constexpr char kClickEvent[]                 = "click";
constexpr char kDateRangeInputInvalidEvent[] = "date-range-input-invalid";
constexpr char kDateInputInvalidEvent[]      = "date-input-invalid";
constexpr char kDateRangeChangedEvent[]      = "date-range-changed";
constexpr char kDateChangedEvent[]           = "date-changed";

/**
 * @brief Pointer-operated calendar launcher within the editor's single tab stop.
 */
class DatePickerButton final : public Button {
private:

    /**
     * @brief Route pointer focus through the owning date picker.
     * @return False because the adjacent editor provides keyboard activation.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override {
        return false;
    }
};

/**
 * @brief Format a civil date for reading outside the editor.
 * @param date Valid Gregorian day.
 * @return Localized date label with an ISO fallback.
 */
std::string LocalizedDate(CalendarView::Date date) {
    return LocalizationManager::GetInstance()
        .Format(
            kCalendarDateLabelKey,
            {
                { kYear,       std::int64_t(int(date.year()))},
                {kMonth, std::int64_t(unsigned(date.month()))},
                {  kDay,   std::int64_t(unsigned(date.day()))}
    })
        .value_or(Detail::FormatCivilDate(date));
}

}

/**
 * @brief Initialize the default single-date field.
 */
DatePicker::DatePicker() : DatePicker(SelectionMode::SINGLE) {
}

/**
 * @brief Create a trigger with a viewport-sized month grid and a localized prompt.
 * @param mode Requested civil date or interval selection.
 */
DatePicker::DatePicker(SelectionMode mode)
    : editor_(std::make_shared<Detail::DatePickerEditor>(*this)),
      clear_(std::make_shared<DatePickerButton>()),
      trigger_(std::make_shared<DatePickerButton>()),
      calendar_(std::make_shared<CalendarView>()),
      mode_(mode) {
    placeholder_ = LocalizationManager::GetInstance()
                       .Format(IsRange() ? kCalendarRangePlaceholderKey : kCalendarPlaceholderKey)
                       .value_or(IsRange() ? kChooseDateRangeText : kChooseDateText);
    trigger_->SetAttribute("accessibility-label", placeholder_);
    clear_->SetAttribute(
        "accessibility-label",
        LocalizationManager::GetInstance().Format("calendar.clear").value_or("Clear date"));
    editor_->SetAttribute(kPlaceholderAttribute, placeholder_);
    calendar_->commit_on_activation_ = !IsRange();
    calendar_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetWidthPercent(node, 100);
        YGNodeStyleSetHeightPercent(node, 100);
    });
    calendar_->SetPhysicalBorder(1, SkColorSetRGB(203, 213, 225));
    calendar_->SetCornerRadius(10);
    const float minWidth = IsRange() ? 216 : 124;
    EditLayout([minWidth](YGNodeRef node) {
        YGNodeStyleSetFlexDirection(node, YGFlexDirectionRow);
        YGNodeStyleSetMinWidth(node, minWidth);
        YGNodeStyleSetMinHeight(node, 26);
    });
    editor_->EditLayout([](YGNodeRef node) {
        YGNodeStyleSetFlexBasis(node, 0);
        YGNodeStyleSetFlexGrow(node, 1);
        YGNodeStyleSetMinWidth(node, 0);
    });
    const auto styleButton = [](YGNodeRef node) {
        YGNodeStyleSetWidth(node, 26);
        YGNodeStyleSetMinHeight(node, 0);
        YGNodeStyleSetFlexShrink(node, 0);
        YGNodeStyleSetPadding(node, YGEdgeHorizontal, 0);
        YGNodeStyleSetPadding(node, YGEdgeVertical, 0);
    };
    trigger_->EditLayout(styleButton);
    clear_->EditLayout(styleButton);
    trigger_->SetAttribute(kButtonColorAttribute, kDefaultButtonColor);
    clear_->SetAttribute(kButtonColorAttribute, kDefaultButtonColor);
    clear_->SetAttribute("icon", "close");
    clear_->SetAttribute("icon-size", "12");
    clear_->SetAttribute("icon-color", "#475569");
    clear_->SetBorderless();
    clear_->SetVisible(false);
    SetBackground(SK_ColorWHITE);
    SetCornerRadius(6);
    SetClipToOutline(true);
    SetBorder(1, SkColorSetRGB(203, 213, 225));
    ElementGroup::InsertChild(0, editor_);
    ElementGroup::InsertChild(1, clear_);
    ElementGroup::InsertChild(2, trigger_);
    RefreshCaption();
}

/**
 * @brief Disconnect the editor if an event or caller retains it after the picker.
 */
DatePicker::~DatePicker() {
    editor_->ClearOwner();
}

/**
 * @brief Route validation and theme properties to the field or the calendar.
 * @param name Declarative property name.
 * @param value UTF-8 text or configured value.
 * @return True for recognized valid input.
 */
bool DatePicker::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "accessibility-label") {
        return editor_->SetAttribute(name, value);
    }
    if (name == kDateAttribute || name == kDateRangeAttribute) {
        return name == (IsRange() ? kDateRangeAttribute : kDateAttribute) && CommitText(value);
    }
    if (name == kMinimumDateAttribute || name == kMaximumDateAttribute ||
        name == kDisabledDatesAttribute) {
        if (!calendar_->SetAttribute(name, value)) {
            return false;
        }
        ValidateSelection();
        return true;
    }
    if (name == kFirstWeekdayAttribute) {
        return calendar_->SetAttribute(name, value);
    }
    if (name == kCalendarWidthAttribute || name == kCalendarHeightAttribute) {
        if (const auto size = Detail::ParseNumber(value)) {
            return SetCalendarSize(
                name == kCalendarWidthAttribute ? SkSize::Make(*size, calendar_size_.height())
                                                : SkSize::Make(calendar_size_.width(), *size));
        }
        return false;
    }
    if (name == kCalendarGapAttribute) {
        const auto gap = Detail::ParseNumber(value);
        if (!gap || *gap < 0 || *gap > 64) {
            return false;
        }
        if (calendar_gap_ != *gap) {
            CloseCalendar();
            calendar_gap_ = *gap;
        }
        return true;
    }
    if (name == kPlaceholderAttribute) {
        placeholder_ = value;
        editor_->SetAttribute(kPlaceholderAttribute, placeholder_);
        if (!selected_) {
            caption_ = placeholder_;
        }
        return true;
    }
    if (name == kEnabledAttribute) {
        if (const auto enabled = Detail::ParseBoolean(value)) {
            SetEnabled(*enabled);
            return true;
        }
        return false;
    }
    if (name == kInputReadOnlyAttribute || name == kReadOnlyAttribute) {
        if (const auto readOnly = Detail::ParseBoolean(value)) {
            SetInputReadOnly(*readOnly);
            return true;
        }
        return false;
    }
    if (name == kAllowClearAttribute) {
        if (const auto allowed = Detail::ParseBoolean(value)) {
            SetAllowClear(*allowed);
            return true;
        }
        return false;
    }
    if (name == kClearColorAttribute) {
        return clear_->SetAttribute("icon-color", value);
    }
    if (name == kErrorColorAttribute) {
        if (auto color = Detail::ParseColor(value)) {
            error_color_ = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == kButtonColorAttribute) {
        return ElementGroup::SetAttribute(kBackgroundAttribute, value);
    }
    if (name == kFocusRingColorAttribute || name == kIndicatorColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            (name == kFocusRingColorAttribute ? focus_ring_color_ : indicator_color_) = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    if (name == kTextColorAttribute || name == kPlaceholderColorAttribute ||
        name == kAccentColorAttribute || name == kFontFamilyAttribute ||
        name == kFontWeightAttribute || name == kFontStyleAttribute || name == kFontSizeAttribute ||
        name == kTextVerticalAlignAttribute) {
        return editor_->SetAttribute(name, value);
    }
    if (name == "icon" || name == kSvgIconAttribute || name == kIconSrcAttribute ||
        name == kSvgIconSrcAttribute) {
        if (!trigger_->SetAttribute(name, value)) {
            return false;
        }
        custom_icon_ = name != "icon" || value != "none";
        Invalidate();
        return true;
    }
    if (name == kIconSizeAttribute) {
        if (!trigger_->SetAttribute(name, value)) {
            return false;
        }
        indicator_size_ = Detail::ParseNumber(value).value_or(indicator_size_);
        Invalidate();
        return true;
    }
    if (name == kIconGapAttribute || name == kPressedColorAttribute ||
        name == kDisabledColorAttribute) {
        return trigger_->SetAttribute(name, value);
    }
    for (const std::string_view property :
         {kBackgroundAttribute,
          kTextColorAttribute,
          kMutedColor,
          kAccentColorAttribute,
          kRangeColor,
          kSelectedTextColor,
          kFontSizeAttribute,
          kFontFamilyAttribute,
          kBorderWidth,
          kBorderColor}) {
        if (name.starts_with(kCalendarPrefix) && name.substr(9) == property) {
            return calendar_->SetAttribute(property, value);
        }
    }
    return ElementGroup::SetAttribute(name, value);
}

/**
 * @brief Update the trigger's enabled state before dismissing any owned popup.
 * @param enabled Whether date input is allowed.
 */
void DatePicker::SetEnabled(bool enabled) {
    const auto keepAlive = weak_from_this().lock();
    Element::SetEnabled(enabled);
    editor_->RefreshInputMode();
    if (!IsEnabled()) {
        RefreshCaption();
        CloseCalendar();
    }
    RefreshClearButton();
}

/**
 * @brief Discard the current draft when switching to calendar-only input.
 * @param readOnly True to disable native editing.
 */
void DatePicker::SetInputReadOnly(bool readOnly) {
    if (input_read_only_ != readOnly) {
        input_read_only_ = readOnly;
        SetVisualState(ElementState::READ_ONLY, readOnly);
        editor_->RefreshInputMode();
        if (readOnly) {
            RefreshCaption();
        }
    }
}

/**
 * @brief Toggle the clear action without changing a value or draft.
 * @param allowClear Whether to display the action for nonempty dates.
 */
void DatePicker::SetAllowClear(bool allowClear) {
    allow_clear_ = allowClear;
    RefreshClearButton();
}

/**
 * @brief Update both bounds in the calendar and publish any resulting value change.
 * @param minimum First selectable date.
 * @param maximum Last selectable date.
 * @return True when the bounds are valid.
 */
bool DatePicker::SetRange(CalendarView::Date minimum, CalendarView::Date maximum) {
    if (!calendar_->SetRange(minimum, maximum)) {
        return false;
    }
    ValidateSelection();
    return true;
}

/**
 * @brief Synchronize the committed selection after disabling specific dates.
 * @param dates Owned valid dates in any order.
 * @return True when the calendar accepts the new set.
 */
bool DatePicker::SetDisabledDates(std::vector<CalendarView::Date> dates) {
    if (!calendar_->SetDisabledDates(std::move(dates))) {
        return false;
    }
    ValidateSelection();
    return true;
}

/**
 * @brief Apply a new popup size without resetting date navigation or keyboard focus.
 * @param size Preferred logical extent.
 * @return True when accepted for the current and subsequent openings.
 */
bool DatePicker::SetCalendarSize(SkSize size) {
    if (!std::isfinite(size.width()) || !std::isfinite(size.height()) || size.width() < 0 ||
        size.height() <= 0 || (IsOpen() && !Popup::Resize(*this, size))) {
        return false;
    }
    calendar_size_ = size;
    return true;
}

/**
 * @brief Set a valid calendar value and synchronize the field.
 * @param date New selection or empty.
 * @return True when accepted.
 */
bool DatePicker::SetDate(std::optional<CalendarView::Date> date) {
    return !IsRange() && SetSelection(date ? std::optional(DateRange{*date, *date}) : std::nullopt);
}

/**
 * @brief Read the last committed value.
 * @return Selected Gregorian date or no value.
 */
std::optional<CalendarView::Date> DatePicker::GetDate() const noexcept {
    return !IsRange() && selected_ ? std::optional(selected_->first) : std::nullopt;
}

/**
 * @brief Update the field with a complete range from application code.
 * @param dates Ordered civil date endpoints or no selection.
 * @return True for an eligible interval in range mode.
 */
bool DatePicker::SetDates(std::optional<DateRange> dates) {
    return IsRange() && SetSelection(dates);
}

/**
 * @brief Read both committed dates together.
 * @return Current endpoints when in range mode.
 */
std::optional<DatePicker::DateRange> DatePicker::GetDates() const noexcept {
    return IsRange() ? selected_ : std::nullopt;
}

/**
 * @brief Identify the configured selection mode.
 * @return True for date intervals.
 */
bool DatePicker::IsRange() const noexcept {
    return mode_ == SelectionMode::RANGE;
}

/**
 * @brief Return the localized caption maintained alongside the ISO editor.
 * @return Borrowed display text for the committed value.
 */
std::string_view DatePicker::GetText() const noexcept {
    return caption_;
}

/**
 * @brief Present the reusable grid, resetting navigation to the current field value.
 * @return True when the calendar receives focus inside the popup.
 */
bool DatePicker::OpenCalendar() {
    const auto self = weak_from_this().lock();
    if (!self || !IsEnabled() || editor_->HasActiveComposition()) {
        return false;
    }
    if (IsOpen()) {
        return true;
    }
    CommitDraft(true);
    if (!IsEnabled() || IsOpen()) {
        return IsOpen();
    }
    if (!listening_) {
        const auto owner = weak_from_this();
        if (owner.expired()) {
            return false;
        }
        calendar_->AddEventListener(
            kDateSelectedEvent, EventPhase::TARGET, [owner](ViewEvent& event) {
                if (auto view = owner.lock()) {
                    auto&       picker = static_cast<DatePicker&>(*view);
                    const auto* text   = std::get_if<std::string>(&event.GetValue());
                    if (picker.IsOpen() && picker.IsEnabled() && text) {
                        if (const auto date = Detail::ParseCivilDate(*text)) {
                            picker.ChooseDate(*date);
                        }
                    }
                }
            });
        listening_ = true;
    }
    first_choice_.reset();
    calendar_->ResetCursor(selected_ ? std::optional(selected_->first) : std::nullopt);
    if (IsRange()) {
        calendar_->SetHighlightedRange(
            selected_ ? std::optional(selected_->first) : std::nullopt,
            selected_ ? std::optional(selected_->second) : std::nullopt);
    }
    if (!Popup::Open(*this, calendar_, calendar_size_, calendar_gap_)) {
        return false;
    }
    if (!calendar_->RequestFocus()) {
        CloseCalendar();
        return false;
    }
    return IsOpen();
}

/**
 * @brief Close through the host so capture and focus are restored together.
 */
void DatePicker::CloseCalendar() {
    first_choice_.reset();
    Popup::Close(*this);
}

/**
 * @brief Report this field's popup ownership.
 * @return True while the calendar is open.
 */
bool DatePicker::IsOpen() const noexcept {
    return Popup::IsOpen(*this);
}

/**
 * @brief Protect the editor and trigger from insertion of unrelated children.
 * @param index Unused insertion index.
 * @param child Unused requested child.
 * @return False for the fixed composite.
 */
bool DatePicker::InsertChild(std::size_t, std::shared_ptr<Element>) {
    return false;
}

/**
 * @brief Retain the internal row order.
 * @param from Unused source index.
 * @param to Unused destination index.
 * @return False for the fixed composite.
 */
bool DatePicker::MoveChild(std::size_t, std::size_t) {
    return false;
}

/**
 * @brief Retain all owned parts of the date field.
 * @param child Unused requested child.
 * @return Empty for the fixed composite.
 */
std::shared_ptr<Element> DatePicker::RemoveChild(const Element&) {
    return {};
}

/**
 * @brief Bind trigger activation and clear obsolete validation when the user edits.
 */
void DatePicker::OnLayout() {
    if (trigger_bound_) {
        return;
    }
    const auto owner = weak_from_this();
    if (owner.expired()) {
        return;
    }
    trigger_->SetOnClick([owner] {
        if (const auto retained = owner.lock()) {
            auto& picker = static_cast<DatePicker&>(*retained);
            static_cast<void>(picker.ActivateCalendar());
        }
    });
    clear_->SetOnClick([owner] {
        if (const auto retained = owner.lock()) {
            auto& picker = static_cast<DatePicker&>(*retained);
            if (picker.IsEnabled() && picker.allow_clear_ && picker.selected_ &&
                picker.SetSelection({})) {
                picker.EmitEvent(kClearEvent);
            }
        }
    });
    editor_->SetOnTextChanged([owner](TextField&) {
        if (const auto retained = owner.lock()) {
            auto& picker = static_cast<DatePicker&>(*retained);
            if (!picker.rejected_draft_.empty()) {
                picker.rejected_draft_.clear();
                picker.Invalidate();
            }
        }
    });
    trigger_bound_ = true;
}

/**
 * @brief Choose the editor for both pointer and programmatic focus delegation.
 * @return Borrowed editor, or no focus target while disabled.
 */
Element* DatePicker::GetProgrammaticFocusTarget() noexcept {
    return IsEnabled() ? editor_.get() : nullptr;
}

/**
 * @brief Query whether the field accepts editable draft input.
 * @return True for an enabled editable picker.
 */
bool DatePicker::CanEdit() const noexcept {
    return IsEnabled() && !input_read_only_;
}

/**
 * @brief Publish click on the composite before opening its calendar.
 * @return True for an enabled, consumed click.
 */
bool DatePicker::ActivateCalendar() {
    if (!IsEnabled()) {
        return false;
    }
    if (EmitEvent(kClickEvent)) {
        static_cast<void>(OpenCalendar());
    }
    return true;
}

/**
 * @brief Include the clear button in layout only when it can do useful work.
 */
void DatePicker::RefreshClearButton() {
    clear_->SetVisible(IsEnabled() && allow_clear_ && selected_.has_value());
}

/**
 * @brief Enforce the same endpoint constraints for text and popup selection.
 * @param revertInvalid Whether to restore the committed caption after rejecting a draft.
 */
void DatePicker::CommitDraft(bool revertInvalid) {
    if (!CanEdit()) {
        return;
    }
    const auto text = editor_->GetText();
    if (text == SerializeSelection()) {
        return;
    }
    if (CommitText(text)) {
        return;
    }
    const bool report = rejected_draft_ != text;
    if (revertInvalid) {
        RefreshCaption();
    } else if (report) {
        rejected_draft_ = text;
        Invalidate();
    }
    if (report) {
        EmitEvent(IsRange() ? kDateRangeInputInvalidEvent : kDateInputInvalidEvent, text);
    }
}

/**
 * @brief Draw the default compact calendar disclosure indicator.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Picker bounds in logical pixels.
 */
void DatePicker::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const auto trigger = trigger_->GetBounds();
    if (!custom_icon_ && bounds.width() >= 20 && indicator_size_ > 0 && !trigger.isEmpty()) {
        const auto size  = std::min({indicator_size_, trigger.width(), trigger.height()});
        const auto color = IsEnabled() ? indicator_color_ : SkColorSetA(indicator_color_, 120);
        Detail::DrawControlGlyph(
            canvas,
            Detail::ControlGlyph::CALENDAR,
            {trigger.centerX(), trigger.centerY()},
            size,
            IsOpen() ? focus_ring_color_ : color);
    }
}

/**
 * @brief Share a single silhouette between the regular and active field borders.
 * @return Current outline style.
 */
Detail::PaintBorderStyle DatePicker::GetPaintBorder() const noexcept {
    auto       border = ElementGroup::GetPaintBorder();
    const auto color  = !rejected_draft_.empty()                       ? error_color_
                        : focused_ && IsEnabled() && HasActiveWindow() ? focus_ring_color_
                                                                       : SK_ColorTRANSPARENT;
    if (SkColorGetA(color) != 0) {
        border.color_ = color;
        border.width_ = std::max(border.width_, 1.f);
    }
    return border;
}

/**
 * @brief Clear a value made invalid by changes to selectable dates.
 */
void DatePicker::ValidateSelection() {
    if (selected_ &&
        (!calendar_->CanSelect(selected_->first) || !calendar_->CanSelect(selected_->second))) {
        static_cast<void>(SetSelection({}));
    } else if (first_choice_ && !calendar_->CanSelect(*first_choice_)) {
        first_choice_.reset();
        calendar_->SetHighlightedRange(
            selected_ ? std::optional(selected_->first) : std::nullopt,
            selected_ ? std::optional(selected_->second) : std::nullopt);
    }
}

/**
 * @brief Publish a complete field value after validating the endpoints.
 * @param value Ordered endpoints in range mode, identical in single mode, or empty.
 * @return True for a value within the currently selectable dates.
 */
bool DatePicker::SetSelection(std::optional<DateRange> value) {
    if (value && (value->second < value->first || !calendar_->CanSelect(value->first) ||
                  !calendar_->CanSelect(value->second))) {
        return false;
    }
    const auto first   = value ? std::optional(value->first) : std::nullopt;
    const bool changed = selected_ != value;
    selected_          = value;
    first_choice_.reset();
    if (IsRange()) {
        calendar_->ResetCursor(first);
        calendar_->SetHighlightedRange(first, value ? std::optional(value->second) : std::nullopt);
    } else {
        static_cast<void>(calendar_->SetDate(first));
    }
    RefreshCaption();
    if (changed) {
        EmitEvent(IsRange() ? kDateRangeChangedEvent : kDateChangedEvent, SerializeSelection());
    }
    return true;
}

/**
 * @brief Treat the first range activation as a draft and the second as a confirmed value.
 * @param date Activated eligible Gregorian date.
 */
void DatePicker::ChooseDate(CalendarView::Date date) {
    if (!IsRange()) {
        CloseCalendar();
        static_cast<void>(SetDate(date));
        return;
    }
    if (!first_choice_) {
        first_choice_ = date;
        calendar_->SetHighlightedRange(date, {});
        return;
    }
    const DateRange endpoints = std::minmax(*first_choice_, date);
    CloseCalendar();
    static_cast<void>(SetDates(endpoints));
}

/**
 * @brief Parse a complete value using the field's configured value shape.
 * @param text Empty string, a canonical ISO date, or two ISO dates separated by a pipe.
 * @return True when all required dates are valid and selectable.
 */
bool DatePicker::CommitText(std::string_view text) {
    if (text.empty()) {
        return SetSelection({});
    }
    if (!IsRange()) {
        const auto date = Detail::ParseCivilDate(text);
        return date && SetDate(*date);
    }
    const auto separator = text.find('|');
    if (separator == std::string_view::npos) {
        return false;
    }
    const auto first = Detail::ParseCivilDate(text.substr(0, separator));
    const auto last  = Detail::ParseCivilDate(text.substr(separator + 1));
    return first && last && SetDates(DateRange{*first, *last});
}

/**
 * @brief Serialize the field for direct editing and change events.
 * @return Canonical date string or empty value.
 */
std::string DatePicker::SerializeSelection() const {
    if (!selected_) {
        return {};
    }
    auto text = Detail::FormatCivilDate(selected_->first);
    if (IsRange()) {
        text += '|';
        text += Detail::FormatCivilDate(selected_->second);
    }
    return text;
}

/**
 * @brief Keep serialized events stable while allowing a localized caption.
 */
void DatePicker::RefreshCaption() {
    RefreshClearButton();
    if (!rejected_draft_.empty()) {
        rejected_draft_.clear();
        Invalidate();
    }
    const auto serialized = SerializeSelection();
    if (editor_->GetText() != serialized) {
        static_cast<void>(editor_->SetText(serialized));
    }
    if (!selected_) {
        caption_ = placeholder_;
        editor_->SetCaption({});
        return;
    }
    caption_ = LocalizedDate(selected_->first);
    if (IsRange()) {
        const auto end = LocalizedDate(selected_->second);
        caption_       = LocalizationManager::GetInstance()
                       .Format(
                           kCalendarRangeLabelKey,
                           {
                               {kStart, caption_},
                               {  kEnd,      end}
        })
                       .value_or(caption_ + kDateRangeSeparator + end);
    }
    editor_->SetCaption(caption_ == serialized ? std::string_view{} : std::string_view(caption_));
}

}
