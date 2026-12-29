/**
 * @file switch.cc
 * @brief Renders a semantic on/off switch through Skia.
 */

#include "switch.h"
#include "../../../renderer/control-relief.h"

#include "../../attr/attributes.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <cmath>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kOffTrackColorAttribute[]   = "off-track-color";
constexpr char kToggleAnimationAttribute[] = "toggle-animation";

/**
 * @brief Text, formats and tokens used by this implementation.
 */
constexpr char kInherit[] = "inherit";

}

/**
 * @brief Reuse binary checked state with a switch indicator.
 * @param text Initial UTF-8 caption.
 */
Switch::Switch(std::string_view text) : CheckBox(text) {
}

/**
 * @brief Construct a switch with an explicit logical track size.
 * @param text Caption following the track.
 * @param track Track width and height. Invalid sizes use the compact defaults.
 */
Switch::Switch(std::string_view text, SkSize track) : CheckBox(text) {
    if (std::isfinite(track.width()) && track.width() > track.height() && track.height() >= 8) {
        track_width_      = track.width();
        indicator_height_ = track.height();
    }
}

/**
 * @brief Apply the animated toggle preference before delegating inherited properties.
 * @param name Attribute name.
 * @param value Declarative token.
 * @return True when accepted.
 */
bool Switch::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kOffTrackColorAttribute) {
        const auto color = Detail::ParseColor(value);
        if (!color && value != kInherit) {
            return false;
        }
        if (off_track_color_ != color) {
            off_track_color_ = color;
            Invalidate();
        }
        return true;
    }
    if (name != kToggleAnimationAttribute) {
        return CheckBox::SetAttribute(name, value);
    }
    if (const auto enabled = Detail::ParseBoolean(value)) {
        SetToggleAnimationEnabled(*enabled);
        return true;
    }
    return false;
}

/**
 * @brief Apply the optional static switch behavior.
 * @param enabled True to animate the next eligible activation.
 */
void Switch::SetToggleAnimationEnabled(bool enabled) noexcept {
    animate_ = enabled;
    if (!enabled) {
        if (const auto id = std::exchange(toggle_animation_, 0)) {
            CancelAnimation(id);
            Invalidate();
        }
    }
}

/**
 * @brief Commit the checked state and animate its artwork independently of layout.
 */
void Switch::Activate() {
    const float from = GetThumbPosition();
    CheckBox::Activate();
    AnimateThumb(from);
}

/**
 * @brief Continue a rebuilt switch without firing its activation callback.
 * @param previous Outgoing switch, borrowed only for its presentation sample.
 */
void Switch::TransitionFrom(const Switch& previous) {
    if (previous.displayed_) {
        AnimateThumb(*previous.displayed_);
    }
}

/**
 * @brief Start or reverse thumb and track interpolation at a displayed position.
 * @param from Last visual position, independent of the new logical value.
 */
void Switch::AnimateThumb(float from) {
    if (const auto id = std::exchange(toggle_animation_, 0)) {
        CancelAnimation(id);
    }
    const float to = IsChecked() ? 1.f : 0.f;
    if (!animate_ || from == to || !IsEnabled() || !HasDisplayClock() ||
        GetWindowAppearance().reduced_motion_) {
        return;
    }
    displayed_        = from;
    thumb_position_   = from;
    animation_target_ = IsChecked();
    const auto duration =
        std::chrono::milliseconds(std::lround(std::lerp(75.f, 220.f, std::abs(to - from))));
    toggle_animation_ = Animate(
        duration,
        Easing::EaseOut(),
        [from, to](Element& target, double progress) {
            auto& control           = static_cast<Switch&>(target);
            control.thumb_position_ = std::lerp(from, to, static_cast<float>(progress));
            if (control.IsChecked() != control.animation_target_ || !control.IsEnabled() ||
                control.GetWindowAppearance().reduced_motion_) {
                control.CancelAnimation(std::exchange(control.toggle_animation_, 0));
            }
            control.MarkPaintDirty();
        },
        [](Element& target) { static_cast<Switch&>(target).toggle_animation_ = 0; });
}

/**
 * @brief Use a running sample only while it still represents the committed value.
 * @return Current presentation fraction.
 */
float Switch::GetThumbPosition() const noexcept {
    if (HasAnimation(toggle_animation_) && animation_target_ == IsChecked() && IsEnabled()) {
        return thumb_position_;
    }
    return IsChecked() ? 1.f : 0.f;
}

/**
 * @brief Render a rounded track and selected or unselected thumb position.
 * @param canvas Borrowed Skia canvas.
 * @param bounds Logical bounds reserved for the indicator.
 */
void Switch::DrawIndicator(SkCanvas& canvas, const SkRect& bounds) const {
    SkPaint paint;
    paint.setAntiAlias(true);
    const auto position = GetThumbPosition();
    displayed_          = position;
    const auto offColor = off_track_color_.value_or(GetIndicatorBorderColor());
    if (position > 0 && position < 1) {
        const auto off = SkColor4f::FromColor(offColor);
        const auto on  = SkColor4f::FromColor(GetButtonColor());
        paint.setColor4f({
            std::lerp(off.fR, on.fR, position),
            std::lerp(off.fG, on.fG, position),
            std::lerp(off.fB, on.fB, position),
            IsArmed() && !HasRelief() ? 180.f / 255.f : std::lerp(off.fA, on.fA, position),
        });
    } else {
        const auto color = position == 0 ? offColor : GetButtonColor();
        paint.setColor(
            IsEnabled() ? (IsArmed() && !HasRelief() ? SkColorSetA(color, 180) : color)
                        : SkColorSetA(color, 115));
    }
    const float radius = bounds.height() / 2;
    canvas.drawRoundRect(bounds, radius, radius, paint);
    const auto fraction = GetWritingDirection() == YGDirectionRTL ? 1 - position : position;
    const auto x        = std::lerp(bounds.left() + radius, bounds.right() - radius, fraction);
    if (HasRelief() && IsEnabled()) {
        const float press = GetStateWeight(ElementState::PRESSED);
        Detail::ControlRelief(
            canvas,
            SkRRect::MakeRectXY(bounds, radius, radius),
            press,
            GetStateWeight(ElementState::HOVER));

        /*
         * Press feedback changes the lighting without distorting the moving circle.
         */
        Detail::ControlThumb(canvas, {x, bounds.centerY()}, radius - 1.5f, SK_ColorWHITE, press);
        return;
    }
    const float thumb = radius - 2.f;
    paint.setColor(0x42000000);
    canvas.drawCircle(x, bounds.centerY() + .55f, thumb + .5f, paint);
    paint.setColor(IsEnabled() ? SK_ColorWHITE : 0xDDF1F2F5);
    canvas.drawCircle(x, bounds.centerY(), thumb, paint);
}

/**
 * @brief Reserve a compact capsule for the switch track.
 * @return Width in logical pixels.
 */
float Switch::GetIndicatorWidth() const noexcept {
    return track_width_;
}

}
