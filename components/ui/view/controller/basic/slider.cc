/**
 * @file slider.cc
 * @brief Implements slider painting and captured pointer interaction.
 */

#include "slider.h"
#include "../../../renderer/control-relief.h"

#include "../../attr/attributes.h"
#include "../../../backend/text-input-event.h"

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
constexpr char kThumbColorAttribute[]     = "thumb-color";
constexpr char kFocusRingColorAttribute[] = "focus-ring-color";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kDragStartedEvent[]  = "drag-started";
constexpr char kDragEndedEvent[]    = "drag-ended";
constexpr char kValueChangedEvent[] = "value-changed";

/**
 * @brief Maximum radius of the draggable thumb in logical pixels.
 */
constexpr float kThumbRadius = 7;

}

/**
 * @brief Accept theme properties for the slider's distinct thumb and focus ring.
 * @param name Declarative property name.
 * @param value Color value.
 * @return True for a valid attribute.
 */
bool Slider::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kThumbColorAttribute || name == kFocusRingColorAttribute) {
        if (const auto color = Detail::ParseColor(value)) {
            (name == kThumbColorAttribute ? thumb_color_ : focus_color_) = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    return ProgressBar::SetAttribute(name, value);
}

/**
 * @brief Replace the mouse-driven value change receiver.
 * @param callback New receiver or empty to clear.
 */
void Slider::SetOnValueChanged(std::function<void(float)> callback) {
    changed_ =
        callback ? std::make_shared<std::function<void(float)>>(std::move(callback)) : nullptr;
}

/**
 * @brief Fill the inset track and preserve the full thumb inside the view clip.
 * @param canvas Borrowed local canvas.
 * @param bounds Local slider bounds.
 */
void Slider::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    const float radius = std::min({kThumbRadius, bounds.width() / 2, bounds.height() / 2});
    auto        track  = bounds;
    track.inset(radius, 0);
    ProgressBar::OnDraw(canvas, track);
    SkPaint paint;
    paint.setAntiAlias(true);
    const auto fraction  = GetWritingDirection() == YGDirectionRTL ? 1 - GetValue() : GetValue();
    const auto x         = track.left() + track.width() * fraction;
    const auto halfWidth = HasRelief() ? radius : radius * (dragging_ ? .77f : .65f);
    const auto thumb =
        SkRect::MakeXYWH(x - halfWidth, bounds.centerY() - radius, halfWidth * 2, radius * 2);
    const float weight = GetStateWeight(ElementState::FOCUS);
    const float focus =
        weight > 0 && !HasPointerFocus() && IsEnabled() && HasActiveWindow() ? weight : 0.f;
    if (focus > 0 && !HasRelief()) {
        paint.setColor(SkColorSetA(focus_color_, static_cast<unsigned>(60 * focus)));
        canvas.drawRoundRect(thumb.makeOutset(2, 2), radius, radius, paint);
    }
    if (HasRelief() && !IsEnabled()) {
        /*
         * The theme fades the entire group. Keep the knob opaque over the rail.
         */
        paint.setColor(thumb_color_);
        canvas.drawCircle(x, bounds.centerY(), radius, paint);
        paint.setStyle(SkPaint::kStroke_Style);
        paint.setStrokeWidth(0);
        paint.setColor(0x59142035);
        canvas.drawCircle(x, bounds.centerY(), radius, paint);
        return;
    }
    if (HasRelief() && IsEnabled()) {
        const float pressed  = GetStateWeight(ElementState::PRESSED);
        const float hover    = GetStateWeight(ElementState::HOVER);
        const float emphasis = std::max(hover * .55f, pressed);
        const float halo     = std::max(emphasis * 45, 48.f * focus);
        const float outer =
            std::min({bounds.height() / 2, radius + 3, x - bounds.left(), bounds.right() - x});
        if (halo > 0) {
            paint.setColor(SkColorSetA(focus_color_, static_cast<unsigned>(halo)));
            canvas.drawCircle(x, bounds.centerY(), outer, paint);
        }

        /*
         * Grow inside the halo while keeping the thumb center and drag range fixed.
         */
        const float room = std::min({x - bounds.left(), bounds.right() - x, outer});
        const float size = std::min(room, radius + emphasis);
        Detail::ControlThumb(canvas, {x, bounds.centerY()}, size, thumb_color_, pressed);
        if (focus > 0 && size > 1) {
            /*
             * Draw inside the thumb at either endpoint, where there is no room for an outer halo.
             */
            const float ring = GetWindowAppearance().increased_contrast_ ? 2.f : 1.5f;
            paint.setStyle(SkPaint::kStroke_Style);
            paint.setStrokeWidth(ring);
            paint.setColor(SkColorSetA(focus_color_, static_cast<unsigned>(255 * focus)));
            canvas.drawCircle(x, bounds.centerY(), size - ring * .5f, paint);
        }
        return;
    }
    paint.setColor(0x45000000);
    canvas.drawRoundRect(thumb.makeOffset(0, .6f), radius, radius, paint);
    paint.setColor(SkColorSetA(thumb_color_, IsEnabled() ? SkColorGetA(thumb_color_) : 140));
    canvas.drawRoundRect(thumb, radius, radius, paint);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setColor(dragging_ ? 0xA0000000 : 0x64000000);
    paint.setStrokeWidth(.75f);
    canvas.drawRoundRect(thumb, radius, radius, paint);
}

/**
 * @brief Advertise a draggable slider track.
 * @return Open-hand cursor.
 */
CursorKind Slider::GetDefaultCursorKind() const noexcept {
    return CursorKind::GRAB;
}

/**
 * @brief Switch to a closed hand as soon as the slider is pressed.
 * @param position Unused pointer position in local logical pixels.
 * @param captured True when the slider owns the pointer.
 * @return Open or closed hand, or AUTO when the gesture has ended.
 */
CursorKind Slider::GetDefaultCursorKindAt(SkPoint position, bool captured) const noexcept {
    static_cast<void>(position);
    if (captured) {
        return dragging_ ? CursorKind::GRABBING : CursorKind::AUTO;
    }
    return CursorKind::GRAB;
}

/**
 * @brief Update the fraction over the same interval used when drawing the thumb.
 * @param event Element-local primary-pointer event.
 * @return True if the slider consumed it.
 */
bool Slider::OnPointer(const PointerEvent& event) {
    using Type = PointerEvent::Type;
    if ((!IsEnabled() && event.type_ != Type::CANCEL) || event.type_ == Type::SCROLL ||
        event.type_ == Type::CONTEXT_MENU) {
        return false;
    }
    const auto bounds    = GetBounds();
    const auto radius    = std::min({kThumbRadius, bounds.width() / 2, bounds.height() / 2});
    const auto available = bounds.width() - 2 * radius;
    const bool rtl       = GetWritingDirection() == YGDirectionRTL;
    if (event.type_ == Type::DOWN) {
        drag_start_          = GetValue();
        dragging_            = true;
        const auto x         = radius + available * (rtl ? 1 - GetValue() : GetValue());
        const auto distance  = event.x_ - x;
        const bool tookThumb = std::abs(distance) <= radius;
        grab_                = tookThumb ? distance : 0;
        Invalidate();
        if (HasEventSubscriber(kDragStartedEvent)) {
            static_cast<void>(EmitEvent(kDragStartedEvent, GetValue()));
        }
        if (tookThumb) {
            return true;
        }
    }
    if (!dragging_) {
        return false;
    }
    if (event.type_ == Type::CANCEL || event.type_ == Type::UP) {
        dragging_ = false;
        Invalidate();
        if (event.type_ == Type::CANCEL) {
            if (HasEventSubscriber(kDragEndedEvent)) {
                static_cast<void>(EmitEvent(kDragEndedEvent, GetValue()));
            }
            return true;
        }
    }
    if (available > 0) {
        const auto fraction = (event.x_ - grab_ - radius) / available;
        SetValue(rtl ? 1 - fraction : fraction);
    }
    if (event.type_ == Type::UP && HasEventSubscriber(kDragEndedEvent)) {
        static_cast<void>(EmitEvent(kDragEndedEvent, GetValue()));
    }
    return true;
}

/**
 * @brief Handle physical arrow movement and normalized endpoints.
 * @param event Portable command.
 * @return True for supported slider keys.
 */
bool Slider::OnTextInput(const TextInputEvent& event) {
    if (event.type_ != TextInputEvent::Type::COMMAND || !IsEnabled()) {
        return false;
    }
    const float step = event.extend_ ? .1f : .01f;
    const bool  rtl  = GetWritingDirection() == YGDirectionRTL;
    switch (event.command_) {
    case TextCommand::ESCAPE:
        if (!dragging_) {
            return false;
        }
        dragging_ = false;
        Invalidate();
        SetValue(drag_start_);
        if (HasEventSubscriber(kDragEndedEvent)) {
            static_cast<void>(EmitEvent(kDragEndedEvent, GetValue()));
        }
        return true;
    case TextCommand::LEFT:  SetValue(GetValue() + (rtl ? step : -step)); break;
    case TextCommand::RIGHT: SetValue(GetValue() + (rtl ? -step : step)); break;
    case TextCommand::DOWN:  SetValue(GetValue() - step); break;
    case TextCommand::UP:    SetValue(GetValue() + step); break;
    case TextCommand::HOME:  SetValue(0); break;
    case TextCommand::END:   SetValue(1); break;
    default:                 return false;
    }
    return true;
}

/**
 * @brief Include the slider in keyboard navigation.
 * @return True for a slider.
 */
bool Slider::AcceptsFocus() const noexcept {
    return true;
}

/**
 * @brief Redraw the focus ring immediately when focus moves.
 * @param focused Whether keyboard input targets the slider.
 */
void Slider::OnFocusChanged(bool focused) {
    static_cast<void>(focused);
    Invalidate();
}

/**
 * @brief Deliver the slider's public value notification after its value is committed.
 * @param value Current normalized value.
 */
void Slider::OnValueChanged(float value) {
    const auto callback = changed_;
    if ((callback || HasEventSubscriber(kValueChangedEvent)) &&
        EmitEvent(kValueChangedEvent, value) && callback) {
        (*callback)(value);
    }
}

}
