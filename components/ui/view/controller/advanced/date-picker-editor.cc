/**
 * @file date-picker-editor.cc
 * @brief Reuses TextField's selection, clipboard, undo and IME behavior for civil dates.
 */

#include "date-picker-editor.h"

#include "date-picker.h"

#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kMaxLengthAttribute[]         = "max-length";
constexpr char kTextVerticalAlignAttribute[] = "text-vertical-align";
constexpr char kOutlineWidthAttribute[]      = "outline-width";

/**
 * @brief Default values and palette entries.
 */
constexpr char kDefaultMaxLength[]    = "64";
constexpr char kDefaultOutlineWidth[] = "0";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kCenter[] = "center";

}

/**
 * @brief Initialize a date draft that fits normal text clipboard and IME input.
 * @param owner Composite owning the editor.
 */
DatePickerEditor::DatePickerEditor(DatePicker& owner) : owner_(&owner) {
    SetAttribute(kMaxLengthAttribute, kDefaultMaxLength);
    SetAttribute(kTextVerticalAlignAttribute, kCenter);
    SetAttribute(kOutlineWidthAttribute, kDefaultOutlineWidth);
    SetBackground(SK_ColorTRANSPARENT);
}

/**
 * @brief Drop the owner reference if the editor survives the composite.
 */
void DatePickerEditor::ClearOwner() noexcept {
    owner_ = nullptr;
}

/**
 * @brief Install a localized inactive presentation of the current value.
 * @param caption UTF-8 localized date caption.
 */
void DatePickerEditor::SetCaption(std::string_view caption) {
    SetInactiveCaption(caption);
}

/**
 * @brief Enable native editing focus only in editable mode.
 */
void DatePickerEditor::RefreshInputMode() {
    TextField::OnFocusChanged(has_focus_ && owner_ && owner_->CanEdit());
}

/**
 * @brief Keep the calendar button from abandoning a pending IME composition.
 * @return True while the editor has native marked text.
 */
bool DatePickerEditor::HasActiveComposition() const noexcept {
    return HasMarkedText();
}

/**
 * @brief Delegate focus availability to the composite.
 * @return True for an enabled picker.
 */
bool DatePickerEditor::AcceptsFocus() const noexcept {
    return owner_ && owner_->IsEnabled();
}

/**
 * @brief Intercept activation outside IME composition and otherwise use the standard editor.
 * @param event Portable text input transaction.
 * @return True when consumed.
 */
bool DatePickerEditor::OnTextInput(const TextInputEvent& event) {
    if (!AcceptsFocus()) {
        return false;
    }
    const auto owner = owner_->weak_from_this().lock();
    if (!owner) {
        return false;
    }
    if (event.type_ == TextInputEvent::Type::COMMAND && !HasMarkedText()) {
        switch (event.command_) {
        case TextCommand::UP:
        case TextCommand::DOWN: return owner_->OpenCalendar();
        case TextCommand::ESCAPE:
            if (owner_->CanEdit()) {
                owner_->RefreshCaption();
                return true;
            }
            return false;
        case TextCommand::ENTER:
            if (owner_->CanEdit()) {
                owner_->CommitDraft(false);
                return true;
            }
            return owner_->ActivateCalendar();
        case TextCommand::ACTIVATE:
            if (!owner_->CanEdit()) {
                return owner_->ActivateCalendar();
            }
            break;
        default: break;
        }
    }
    return owner_->CanEdit() && TextField::OnTextInput(event);
}

/**
 * @brief Select text in editable mode and open on a complete calendar-only press.
 * @param event Editor-local pointer input.
 * @return True while the base editor handles the gesture.
 */
bool DatePickerEditor::OnPointer(const PointerEvent& event) {
    if (event.type_ == PointerEvent::Type::CANCEL) {
        const bool pressed = std::exchange(calendar_press_, false);
        return TextField::OnPointer(event) || pressed;
    }
    if (!AcceptsFocus()) {
        calendar_press_ = false;
        return false;
    }
    if (owner_->CanEdit()) {
        return TextField::OnPointer(event);
    }
    if (event.type_ == PointerEvent::Type::DOWN) {
        calendar_press_ = true;
        return true;
    }
    if (event.type_ == PointerEvent::Type::UP && std::exchange(calendar_press_, false)) {
        const auto bounds = GetBounds();
        if (SkRect::MakeWH(bounds.width(), bounds.height()).contains(event.x_, event.y_)) {
            static_cast<void>(owner_->ActivateCalendar());
        }
        return true;
    }
    return calendar_press_;
}

/**
 * @brief Use the shared focus session and settle drafts when the user leaves the editor.
 * @param focused New logical focus state.
 */
void DatePickerEditor::OnFocusChanged(bool focused) {
    has_focus_       = focused;
    const auto owner = owner_ ? owner_->weak_from_this().lock() : nullptr;
    RefreshInputMode();
    if (owner) {
        owner_->focused_ = focused;
        owner_->Invalidate();
        if (owner_->CanEdit() && !focused) {
            owner_->CommitDraft(true);
        }
    }
}

/**
 * @brief Disable native text editing while the field is calendar-only or disabled.
 * @return Portable native input state.
 */
TextInputState DatePickerEditor::GetTextInputState() const {
    return QueryTextInputState(TextInputQuery::FULL);
}

/**
 * @brief Honor calendar-only mode for scoped as well as full input queries.
 * @param query Requested text and candidate geometry.
 * @return Current editor context or disabled input.
 */
TextInputState DatePickerEditor::QueryTextInputState(TextInputQuery query) const {
    return owner_ && owner_->CanEdit() ? TextField::QueryTextInputState(query) : TextInputState{};
}

}
