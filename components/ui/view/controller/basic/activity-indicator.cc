/**
 * @file activity-indicator.cc
 * @brief Animates a simple Skia arc using display-paced host frames.
 */

#include "activity-indicator.h"

#include "../../attr/attributes.h"
#include "../../../backend/window-appearance.h"
#include "../../../renderer/fit-rect.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"

#include <cmath>

namespace XOS::UI {
namespace {

/**
 * @brief Declarative property names.
 */
constexpr char kRunningAttribute[] = "running";
constexpr char kColorAttribute[]   = "color";

/**
 * @brief Event names used to route actions through the view tree.
 */
constexpr char kRunningChangedEvent[] = "running-changed";

}

/**
 * @brief Update spinner properties or delegate to Element.
 * @param name Declarative property.
 * @param value Attribute value.
 * @return True when recognized and valid.
 */
bool ActivityIndicator::SetAttribute(std::string_view name, std::string_view value) {
    if (name == kRunningAttribute) {
        if (auto running = Detail::ParseBoolean(value)) {
            SetRunning(*running);
            return true;
        }
        return false;
    }
    if (name == kColorAttribute) {
        if (auto color = Detail::ParseColor(value)) {
            color_ = *color;
            Invalidate();
            return true;
        }
        return false;
    }
    return Element::SetAttribute(name, value);
}

/**
 * @brief Update the running state and prepare the next visible frame.
 * @param running True when the indicator should spin.
 */
void ActivityIndicator::SetRunning(bool running) {
    if (running && !CanStartAnimation()) {
        return;
    }
    if (running_ != running) {
        running_ = running;
        start_.reset();
        SetFrameUpdatesEnabled(running);
        Invalidate();
        if (HasEventSubscriber(kRunningChangedEvent)) {
            static_cast<void>(EmitEvent(kRunningChangedEvent, running));
        }
    }
}

/**
 * @brief Return the requested activity state.
 * @return True when the activity indicator is active.
 */
bool ActivityIndicator::IsRunning() const noexcept {
    return running_;
}

/**
 * @brief Evaluate the current arc angle from the monotonic UI clock.
 * @param time Native-paced frame time.
 * @return True while the animation is active.
 */
bool ActivityIndicator::OnFrame(Window::Clock::time_point time) {
    if (!running_) {
        return false;
    }
    if (GetWindowAppearance().reduced_motion_ || !HasDisplayClock()) {
        angle_ = 0;
        start_.reset();
        return false;
    }
    if (!start_) {
        start_ = time;
    }
    const auto seconds = std::chrono::duration<float>(time - *start_).count();
    angle_             = std::fmod(seconds, 1.f) * 360.f;
    return true;
}

/**
 * @brief Measure the default circular geometry.
 * @return Logical activity indicator dimensions.
 */
SkSize ActivityIndicator::MeasureContent() const noexcept {
    return SkSize::Make(24, 24);
}

/**
 * @brief Draw a rounded open arc inside the fitted square.
 * @param canvas Borrowed local canvas.
 * @param bounds Local indicator bounds.
 */
void ActivityIndicator::OnDraw(SkCanvas& canvas, const SkRect& bounds) {
    if (!running_) {
        return;
    }
    auto       arc    = Detail::FitRect(SkSize::Make(1, 1), bounds);
    const auto stroke = arc.width() * 0.12f;
    arc.inset(stroke, stroke);
    SkPaint paint;
    paint.setAntiAlias(true);
    paint.setColor(color_);
    paint.setStyle(SkPaint::kStroke_Style);
    paint.setStrokeWidth(stroke);
    paint.setStrokeCap(SkPaint::kRound_Cap);
    canvas.drawArc(arc, angle_, 260, false, paint);
}

}
