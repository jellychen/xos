/**
 * @file radio-button.cc
 * @brief Implements exclusive sibling radio selection and Skia painting.
 */

#include "radio-button.h"
#include "../../../backend/text-input-event.h"
#include "../../../renderer/control-relief.h"

#include "../../base/element-group.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kGroupAttribute[] = "group";

}

/**
 * @brief Create a radio control with checkbox text and focus behavior.
 * @param text Initial option caption.
 */
RadioButton::RadioButton(std::string_view text) : CheckBox(text) {
}

/**
 * @brief Store the selection group or apply an inherited property.
 * @param name Declarative property name.
 * @param value Property value.
 * @return True if accepted.
 */
bool RadioButton::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kGroupAttribute) {
        group_ = value;
        return true;
    }
    return CheckBox::SetAttribute(name, value);
}

/**
 * @brief Set one checked option while allowing observers to mutate the tree.
 */
void RadioButton::Activate() {
    if (!IsChecked()) {
        if (auto* parent = dynamic_cast<ElementGroup*>(GetParent())) {
            std::vector<std::shared_ptr<RadioButton>> checked;
            for (const auto& child : parent->GetChildren()) {
                if (auto radio = std::dynamic_pointer_cast<RadioButton>(child);
                    radio && radio.get() != this && radio->group_ == group_ && radio->IsChecked()) {
                    checked.push_back(std::move(radio));
                }
            }
            for (const auto& radio : checked) {
                radio->ChangeChecked(false);
            }
        }
        ChangeChecked(true);
    }
    Button::Activate();
}

/**
 * @brief Route text editing commands from the native input system.
 * @param event Input or control event being dispatched.
 * @return True if the input was consumed.
 */
bool RadioButton::OnTextInput(const TextInputEvent& event) {
    if (!IsEnabled() || event.type_ != TextInputEvent::Type::COMMAND) {
        return CheckBox::OnTextInput(event);
    }
    bool forward;
    switch (event.command_) {
    case TextCommand::UP:   forward = false; break;
    case TextCommand::DOWN: forward = true; break;
    case TextCommand::LEFT:
    case TextCommand::RIGHT:
        forward =
            (event.command_ == TextCommand::RIGHT) != (GetWritingDirection() == YGDirectionRTL);
        break;
    default: return CheckBox::OnTextInput(event);
    }
    const auto* parent = dynamic_cast<ElementGroup*>(GetParent());
    if (!parent) {
        return false;
    }
    const auto  siblings = parent->GetChildren();
    std::size_t i        = 0;
    while (i < siblings.size() && siblings[i].get() != this) {
        ++i;
    }
    if (i == siblings.size()) {
        return false;
    }
    for (std::size_t step = 1; step < siblings.size(); ++step) {
        i               = forward ? (i + 1) % siblings.size() : (i ? i - 1 : siblings.size() - 1);
        const auto next = std::dynamic_pointer_cast<RadioButton>(siblings[i]);
        if (!next || next->group_ != group_ || !next->IsVisible() || !next->IsEnabled()) {
            continue;
        }
        if (next->RequestFocus() && next->GetParent() == parent && next->HasActiveKeyboardFocus() &&
            next->IsEnabled() && next->IsVisible() && next->group_ == group_) {
            next->Activate();
        }
        return true;
    }
    return false;
}

/**
 * @brief Draw a radio ring and its selection dot.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Logical indicator area.
 */
void RadioButton::DrawIndicator(SkCanvas& canvas, const SkRect& bounds) const {
    const auto radius = bounds.height() / 2 - 1;
    const auto x      = bounds.left() + bounds.height() / 2;
    SkPaint    paint;
    paint.setAntiAlias(true);
    paint.setColor(GetIndicatorFill());
    canvas.drawCircle(x, bounds.centerY(), radius, paint);
    if (HasRelief() && IsEnabled()) {
        const auto circle =
            SkRect::MakeXYWH(x - radius, bounds.centerY() - radius, 2 * radius, 2 * radius);
        Detail::ControlRelief(
            canvas,
            SkRRect::MakeOval(circle),
            GetStateWeight(ElementState::PRESSED),
            GetStateWeight(ElementState::HOVER));
    }
    paint.setColor(GetIndicatorBorder());
    paint.setStrokeWidth(HasRelief() ? 0 : 1);
    paint.setStyle(SkPaint::kStroke_Style);
    canvas.drawCircle(x, bounds.centerY(), radius, paint);
    const float amount = GetStateWeight(ElementState::CHECKED);
    if (amount > 0) {
        paint.setColor(GetIndicatorMark());
        paint.setStyle(SkPaint::kFill_Style);
        canvas.drawCircle(x, bounds.centerY(), radius * .48f * amount, paint);
    }
}

/**
 * @brief Identify RadioButton to native accessibility clients.
 * @return The semantic role for this control.
 */
AccessibilityRole RadioButton::GetAccessibilityRole() const noexcept {
    return AccessibilityRole::RADIO_BUTTON;
}

}
