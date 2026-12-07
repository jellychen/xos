/**
 * @file check-box.cc
 * @brief Paints and updates the binary state of a checkbox.
 */

#include "check-box.h"

#include "../../attr/attributes.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Logical width reserved for the drawn indicator and caption separation.
 */
constexpr float kIndicatorWidth = 44;

}

/**
 * @brief Choose legible foreground text over the default clear fill.
 * @param text Initial UTF-8 caption.
 */
CheckBox::CheckBox(std::string_view text) : Button(text) {
    SetTextColor(SkColorSetRGB(28, 31, 38));
}

/**
 * @brief Accept the checked attribute and the button's inherited properties.
 * @param name Declarative property name.
 * @param value Borrowed property value.
 * @return True when the attribute was recognized and parsed.
 */
bool CheckBox::SetAttribute(std::string_view name, std::string_view value) {
    if (name == "checked") {
        if (auto checked = Detail::ParseBoolean(value)) {
            SetChecked(*checked);
            return true;
        }
        return false;
    }
    return Button::SetAttribute(name, value);
}

/**
 * @brief Update the checked state without reporting a user gesture.
 * @param checked New binary value.
 */
void CheckBox::SetChecked(bool checked) noexcept {
    if (checked_ != checked) {
        checked_ = checked;
        Invalidate();
    }
}

/**
 * @brief Return the checkbox's current value.
 * @return True when checked.
 */
bool CheckBox::IsChecked() const noexcept {
    return checked_;
}

/**
 * @brief Replace the checked state receiver.
 * @param callback Function called for semantic value changes.
 */
void CheckBox::SetOnCheckedChanged(std::function<void(bool)> callback) {
    changed_ =
        callback ? std::make_shared<std::function<void(bool)>>(std::move(callback)) : nullptr;
}

/**
 * @brief Account for the indicator before the optional text.
 * @return Logical dimensions.
 */
SkSize CheckBox::MeasureContent() const {
    const auto text = Label::MeasureContent();
    return SkSize::Make(kIndicatorWidth + text.width(), std::max(20.f, text.height()));
}

/**
 * @brief Draw the control's indicator and caption.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Local control bounds.
 */
void CheckBox::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    DrawIndicator(canvas, SkRect::MakeXYWH(5, bounds.centerY() - 9, 34, 18));
    DrawText(
        canvas,
        SkRect::MakeLTRB(kIndicatorWidth, bounds.top(), bounds.right(), bounds.bottom()),
        false);
}

/**
 * @brief Activate the checkbox and notify both semantic receivers.
 */
void CheckBox::Activate() {
    ChangeChecked(!checked_);
    Button::Activate();
}

/**
 * @brief Paint a square check indicator.
 * @param canvas Borrowed local canvas.
 * @param bounds Available indicator area.
 */
void CheckBox::DrawIndicator(SkCanvas& canvas, const SkRect& bounds) const {
    const auto box =
        SkRect::MakeXYWH(bounds.left(), bounds.top(), bounds.height(), bounds.height());
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(IsChecked() ? GetButtonColor() : SkColorSetRGB(179, 186, 199));
    paint.setAlphaf(IsEnabled() ? 1.f : 0.45f);
    canvas.drawRoundRect(box, 4, 4, paint);
    if (IsChecked()) {
        paint.setColor(SK_ColorWHITE);
        paint.setStrokeWidth(2);
        paint.setStrokeCap(SkPaint::kRound_Cap);
        canvas.drawLine(box.left() + 4, box.centerY(), box.centerX() - 1, box.bottom() - 5, paint);
        canvas.drawLine(box.centerX() - 1, box.bottom() - 5, box.right() - 4, box.top() + 5, paint);
    }
}

/**
 * @brief Change the selected value and notify the semantic receiver.
 * @param checked New checked state.
 */
void CheckBox::ChangeChecked(bool checked) {
    if (checked == checked_) {
        return;
    }
    SetChecked(checked);
    if (auto callback = changed_; EmitEvent("checked-changed", checked_) && callback) {
        (*callback)(checked_);
    }
}

/**
 * @brief Identify CheckBox to native accessibility clients.
 * @return The semantic role for this control.
 */
AccessibilityRole CheckBox::GetAccessibilityRole() const noexcept {
    return AccessibilityRole::CHECK_BOX;
}

/**
 * @brief Describe the control using its current displayed text or state.
 * @param node Snapshot receiving the exposed values.
 */
void CheckBox::DescribeAccessibility(AccessibilityNode& node) const {
    Button::DescribeAccessibility(node);
    node.value_ = IsChecked();
}

}
