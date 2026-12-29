/**
 * @file check-box.cc
 * @brief Paints and updates the binary state of a checkbox.
 */

#include "check-box.h"
#include "../../../renderer/control-relief.h"

#include "../../attr/attributes.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kCheckedAttribute[]              = "checked";
constexpr char kIndicatorColorAttribute[]       = "indicator-color";
constexpr char kIndicatorBorderColorAttribute[] = "indicator-border-color";
constexpr char kIndicatorMarkColorAttribute[]   = "indicator-mark-color";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kCheckedChangedEvent[] = "checked-changed";

/**
 * @brief Distance between the leading edge, indicator and caption.
 */
constexpr float kLeading = 5;

/**
 * @brief Gap between indicator and caption.
 */
constexpr float kGap = 8;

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
    if (name == kCheckedAttribute) {
        if (auto checked = Detail::ParseBoolean(value)) {
            SetChecked(*checked);
            return true;
        }
        return false;
    }
    constexpr std::pair<std::string_view, SkColor CheckBox::*> kIndicatorColors[]{
        {      kIndicatorColorAttribute,        &CheckBox::indicator_color_},
        {kIndicatorBorderColorAttribute, &CheckBox::indicator_border_color_},
        {  kIndicatorMarkColorAttribute,   &CheckBox::indicator_mark_color_},
    };
    for (const auto& [property, target] : kIndicatorColors) {
        if (name == property) {
            const auto color = Detail::ParseColor(value);
            if (!color) {
                return false;
            }
            if (this->*target == *color) {
                return true;
            }
            this->*target = *color;
            Invalidate();
            return true;
        }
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
        SetVisualState(ElementState::CHECKED, checked);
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
    return SkSize::Make(
        kLeading + GetIndicatorWidth() + kGap + text.width(),
        std::max(indicator_height_ + 4.f, text.height()));
}

/**
 * @brief Draw the control's indicator and caption.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Local control bounds.
 */
void CheckBox::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const auto width = GetIndicatorWidth();
    const bool rtl   = GetWritingDirection() == YGDirectionRTL;
    const auto x     = rtl ? bounds.right() - kLeading - width : bounds.left() + kLeading;
    const auto indicator =
        SkRect::MakeXYWH(x, bounds.centerY() - indicator_height_ * .5f, width, indicator_height_);
    const float focus = HasPointerFocus() ? 0 : GetStateWeight(ElementState::FOCUS);
    if (focus > 0 && IsEnabled() && HasActiveWindow()) {
        SkPaint ring;
        ring.setAntiAlias(true);
        const bool contrast = GetWindowAppearance().increased_contrast_;
        ring.setColor(SkColorSetA(
            GetFocusRingColor(), static_cast<unsigned>((contrast ? 255 : 206) * focus)));
        ring.setStyle(SkPaint::kStroke_Style);
        ring.setStrokeWidth(contrast ? 2.f : 1.5f);
        const bool round =
            width > indicator_height_ || GetAccessibilityRole() == AccessibilityRole::RADIO_BUTTON;
        const auto radius = round ? indicator_height_ * .5f + 2 : 6.f;
        canvas.drawRoundRect(indicator.makeOutset(2, 2), radius, radius, ring);
    }
    if (HasRelief() && IsEnabled() && focus == 0) {
        const auto  hover    = GetStateWeight(ElementState::HOVER);
        const auto  press    = GetStateWeight(ElementState::PRESSED);
        const float emphasis = std::max(hover * .60f, press);
        if (emphasis > 0) {
            const bool round = width > indicator_height_ ||
                               GetAccessibilityRole() == AccessibilityRole::RADIO_BUTTON;
            const float spread = 2.f * emphasis;
            const float radius = (round ? indicator_height_ * .5f : 4.f) + spread;
            SkPaint     halo;
            halo.setAntiAlias(true);
            halo.setColor(SkColorSetA(GetFocusRingColor(), static_cast<unsigned>(39 * emphasis)));
            canvas.drawRoundRect(indicator.makeOutset(spread, spread), radius, radius, halo);
        }
    }
    DrawIndicator(canvas, indicator);
    auto caption = bounds;
    if (rtl) {
        caption.fRight = indicator.left() - kGap;
    } else {
        caption.fLeft = indicator.right() + kGap;
    }
    DrawText(canvas, caption, false);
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
    const auto box = bounds.makeInset(.5f, .5f);
    SkPaint    paint;
    paint.setAntiAlias(true);
    paint.setColor(GetIndicatorFill());
    canvas.drawRoundRect(box, 4, 4, paint);
    if (HasRelief() && IsEnabled()) {
        Detail::ControlRelief(
            canvas,
            SkRRect::MakeRectXY(box, 4, 4),
            GetStateWeight(ElementState::PRESSED),
            GetStateWeight(ElementState::HOVER));
    }
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setColor(GetIndicatorBorder());
    paint.setStrokeWidth(HasRelief() ? 0 : 1);
    canvas.drawRoundRect(box, 4, 4, paint);
    const float amount = GetStateWeight(ElementState::CHECKED);
    if (amount > 0) {
        paint.setColor(GetIndicatorMark());
        paint.setStrokeWidth(1.75f);
        paint.setStrokeCap(SkPaint::kRound_Cap);
        const SkPoint start{box.left() + 3.5f, box.centerY()};
        const SkPoint bend{box.centerX() - 1, box.bottom() - 4.5f};
        const SkPoint end{box.right() - 3.5f, box.top() + 4.5f};
        const float   first    = (bend - start).length();
        const float   length   = (end - bend).length();
        const float   distance = amount * (first + length);
        canvas.drawLine(start, start + (bend - start) * std::min(1.f, distance / first), paint);
        if (distance > first) {
            canvas.drawLine(bend, bend + (end - bend) * ((distance - first) / length), paint);
        }
    }
}

/**
 * @brief Reserve one compact square for the check or radio marker.
 * @return Indicator width in logical pixels.
 */
float CheckBox::GetIndicatorWidth() const noexcept {
    return 16;
}

/**
 * @brief Resolve supported states to a fill with consistent feedback.
 * @param unselected Optional override for the switch track.
 * @return Current ARGB fill.
 */
SkColor CheckBox::GetIndicatorFill(std::optional<SkColor> unselected) const noexcept {
    const auto  off    = unselected.value_or(indicator_color_);
    const auto  on     = GetButtonColor();
    const float amount = GetStateWeight(ElementState::CHECKED);
    const auto  mix    = [amount](unsigned a, unsigned b) {
        return static_cast<unsigned>(std::lround(std::lerp(float(a), float(b), amount)));
    };
    const auto color = SkColorSetARGB(
        mix(SkColorGetA(off), SkColorGetA(on)),
        mix(SkColorGetR(off), SkColorGetR(on)),
        mix(SkColorGetG(off), SkColorGetG(on)),
        mix(SkColorGetB(off), SkColorGetB(on)));
    return IsEnabled() ? (IsArmed() && !HasRelief() ? SkColorSetA(color, 180) : color)
                       : SkColorSetA(color, 115);
}

/**
 * @brief Resolve a soft boundary for the selected or inactive state.
 * @return Current ARGB border.
 */
SkColor CheckBox::GetIndicatorBorder() const noexcept {
    if (HasRelief() && IsEnabled()) {
        const float checked = GetStateWeight(ElementState::CHECKED);
        const float hover =
            std::max(GetStateWeight(ElementState::HOVER), GetStateWeight(ElementState::PRESSED));
        const auto  base   = SkColor4f::FromColor(indicator_border_color_);
        const auto  accent = SkColor4f::FromColor(GetButtonColor());
        const float mix    = std::max(checked, hover * .75f);
        return SkColor4f{
            std::lerp(base.fR, accent.fR, mix),
            std::lerp(base.fG, accent.fG, mix),
            std::lerp(base.fB, accent.fB, mix),
            std::lerp(base.fA, accent.fA * .75f, checked)}
            .toSkColor();
    }
    return !IsEnabled()  ? SkColorSetA(indicator_border_color_, 110)
           : IsChecked() ? SkColorSetA(indicator_border_color_, 125)
                         : indicator_border_color_;
}

/**
 * @brief Read the base border tint so an animated switch can blend its off rail.
 * @return Configured ARGB outline color.
 */
SkColor CheckBox::GetIndicatorBorderColor() const noexcept {
    return indicator_border_color_;
}

/**
 * @brief Retain the contrasting mark with reduced strength for disabled controls.
 * @return Current ARGB mark color.
 */
SkColor CheckBox::GetIndicatorMark() const noexcept {
    return IsEnabled() ? indicator_mark_color_ : SkColorSetA(indicator_mark_color_, 175);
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
    if (auto callback = changed_; EmitEvent(kCheckedChangedEvent, checked_) && callback) {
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
