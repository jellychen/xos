/**
 * @file slider.cc
 * @brief Implements slider painting and captured pointer interaction.
 */

#include "slider.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <algorithm>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Maximum radius of the draggable thumb in logical pixels.
 */
constexpr float kThumbRadius = 7;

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
    paint.setColor(GetProgressColor());
    canvas.drawCircle(track.left() + track.width() * GetValue(), bounds.centerY(), radius, paint);
}

/**
 * @brief Update the fraction over the same interval used when drawing the thumb.
 * @param event Element-local primary-pointer event.
 * @return True if the slider consumed it.
 */
bool Slider::OnPointer(const PointerEvent& event) {
    if (event.type_ == PointerEvent::Type::SCROLL) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::DOWN) {
        dragging_ = true;
    }
    if (!dragging_) {
        return false;
    }
    if (event.type_ == PointerEvent::Type::CANCEL) {
        dragging_ = false;
        return true;
    }
    if (event.type_ == PointerEvent::Type::UP) {
        dragging_ = false;
    }
    const auto  bounds    = GetBounds();
    const float radius    = std::min({kThumbRadius, bounds.width() / 2, bounds.height() / 2});
    const auto  available = bounds.width() - 2 * radius;
    if (available > 0) {
        const auto previous = GetValue();
        SetValue((event.x_ - radius) / available);
        if (previous != GetValue()) {
            const auto value = GetValue();
            if (auto callback = changed_; EmitEvent("value-changed", value) && callback) {
                (*callback)(value);
            }
        }
    }
    return true;
}

}
