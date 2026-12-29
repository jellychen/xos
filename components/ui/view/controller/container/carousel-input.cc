/**
 * @file carousel-input.cc
 * @brief Handles pointer gestures, keyboard navigation and idle carousel playback.
 */

#include "carousel.h"

#include "../../../backend/pointer-event.h"
#include "../../../backend/text-input-event.h"

#include <algorithm>
#include <cmath>

namespace XOS::UI {
namespace {

/**
 * @brief Pointer travel needed to start following a drag, in logical pixels.
 */
constexpr double kDragSlop = 5;

/**
 * @brief Part of a slide step required to advance after a slow drag.
 */
constexpr double kDragThreshold = .24;

/**
 * @brief Recent finger velocity contributes this amount of projected travel.
 */
constexpr std::chrono::duration<double> kProjection{.12};

/**
 * @brief Time a pointer speed sample remains useful after the last movement.
 */
constexpr auto kSampleAge = std::chrono::milliseconds(110);

/**
 * @brief Minimum separation of accepted wheel steps.
 */
constexpr auto kWheelInterval = std::chrono::milliseconds(240);

}

/**
 * @brief Restart the idle interval and register for frames only when work can become due.
 */
void Carousel::Rearm() noexcept {
    autoplay_due_.reset();
    SetFrameUpdatesEnabled(options_.autoplay_ || transition_start_.has_value());
    if (options_.autoplay_) {
        InvalidateAppearance();
    }
}

/**
 * @brief Advance on the host's paint clock and use a single deadline while idle.
 * @param now Now.
 * @return True when another animation frame is needed.
 */
bool Carousel::OnFrame(Window::Clock::time_point now) {
    if (transition_start_) {
        const std::chrono::duration<double, std::milli> elapsed  = now - *transition_start_;
        const auto                                      duration = options_.duration_.count();
        const auto t = duration == 0 || GetWindowAppearance().reduced_motion_
                           ? 1.
                           : std::clamp(elapsed.count() / duration, 0., 1.);
        if (t >= 1.) {
            position_ = destination_ = static_cast<double>(current_.value_or(0));
            transition_start_.reset();
            fade_source_.reset();
        } else {
            fade_progress_ = std::clamp(options_.easing_.Evaluate(t), 0., 1.);
            position_      = std::lerp(start_position_, destination_, fade_progress_);
        }
        RefreshSlides();
        if (transition_start_) {
            return true;
        }
        if (!options_.autoplay_) {
            SetFrameUpdatesEnabled(false);
        }
    }
    const auto focus = focused_.lock();
    const bool focusWithin =
        focus && focus->GetState() == ElementState::FOCUS && !focus->GetBounds().isEmpty();
    if (!options_.autoplay_ || !IsEnabled() || focusWithin || drag_anchor_ ||
        GetState() == ElementState::HOVER || GetWindowAppearance().reduced_motion_ ||
        !Adjacent(1)) {
        autoplay_due_.reset();
        return false;
    }
    if (!autoplay_due_) {
        autoplay_due_ = now + options_.interval_;
    }
    if (now >= *autoplay_due_) {
        static_cast<void>(Next());
        if (!transition_start_) {
            autoplay_due_ = now + options_.interval_;
            InvalidateAt(*autoplay_due_);
        }
        return transition_start_.has_value();
    }
    InvalidateAt(*autoplay_due_);
    return false;
}

/**
 * @brief Restart the full autoplay interval after the pointer leaves.
 */
void Carousel::OnPointerLeave() noexcept {
    Rearm();
}

/**
 * @brief Return the relevant local pointer coordinate.
 * @param event Input or control event being dispatched.
 * @return Pointer coordinate along the scrolling axis.
 */
double Carousel::PointerAxis(const PointerEvent& event) const noexcept {
    return options_.direction_ == CarouselDirection::HORIZONTAL ? event.x_ : event.y_;
}

/**
 * @brief Maintain child click behavior while allowing unused presses to drag the track.
 * @param event Input or control event being dispatched.
 * @return True if the control handled the pointer event.
 */
bool Carousel::OnPointer(const PointerEvent& event) {
    using Type     = PointerEvent::Type;
    const auto now = Window::Clock::now();
    if (event.type_ == Type::SCROLL) {
        if (!options_.mousewheel_ || event.scroll_source_ == PointerEvent::ScrollSource::MOMENTUM) {
            return false;
        }
        const auto delta = options_.direction_ == CarouselDirection::VERTICAL ||
                                   std::abs(event.scroll_y_) > std::abs(event.scroll_x_)
                               ? event.scroll_y_
                               : event.scroll_x_;
        if (!std::isfinite(delta) || std::abs(delta) < 1 || !Adjacent(delta > 0 ? 1 : -1)) {
            return false;
        }
        if (now >= wheel_ready_) {
            wheel_ready_ = now + kWheelInterval;
            static_cast<void>(delta > 0 ? Next() : Prev());
        }
        return true;
    }
    const auto axis = PointerAxis(event);
    if (event.type_ == Type::DOWN) {
        if (!options_.draggable_ || LastIndex() == 0 || Pitch() <= 0 || !std::isfinite(axis)) {
            return false;
        }
        drag_anchor_ = drag_last_axis_ = axis;
        drag_sample_                   = now;
        drag_speed_                    = 0;
        drag_origin_                   = position_;
        dragging_                      = false;
        Rearm();
        return true;
    }
    if (!drag_anchor_) {
        return false;
    }
    if (event.type_ == Type::MOVE && std::isfinite(axis)) {
        const auto distance = axis - *drag_anchor_;
        if (!dragging_ && std::abs(distance) < kDragSlop) {
            return true;
        }
        if (!dragging_) {
            dragging_    = true;
            drag_origin_ = position_;
            transition_start_.reset();
            fade_source_.reset();
        }
        const std::chrono::duration<double> period = now - drag_sample_;
        if (period.count() >= .004) {
            drag_speed_ =
                period <= kSampleAge
                    ? std::lerp(drag_speed_, (axis - drag_last_axis_) / period.count(), .5)
                    : 0.;
            drag_last_axis_ = axis;
            drag_sample_    = now;
        }
        const auto requested = drag_origin_ - std::clamp(distance / Pitch(), -1., 1.);
        position_            = requested;
        if (!options_.loop_) {
            const auto edge    = std::clamp(requested, 0., static_cast<double>(LastIndex()));
            const auto outside = requested - edge;
            position_          = options_.effect_ == CarouselEffect::FADE
                                     ? edge
                                     : edge + .35 * outside / (1 + std::abs(outside));
        }
        RefreshSlides();
        InvalidateAppearance();
        return true;
    }
    if (event.type_ == Type::UP || event.type_ == Type::CANCEL) {
        const auto anchor  = *drag_anchor_;
        const bool dragged = dragging_;
        drag_anchor_.reset();
        dragging_ = false;
        if (dragged && event.type_ == Type::UP && std::isfinite(axis)) {
            const auto extra =
                now - drag_sample_ <= kSampleAge
                    ? std::clamp(drag_speed_ * kProjection.count(), -Pitch() * .5, Pitch() * .5)
                    : 0.;
            const auto projected = (axis - anchor + extra) / Pitch();

            /*
             * The logical selection may already be a different page during an interrupted slide.
             */
            const auto center  = std::round(drag_origin_);
            auto       landing = std::abs(projected) >= kDragThreshold
                                     ? center - std::copysign(1., projected)
                                     : center;
            if (!options_.loop_) {
                landing = std::clamp(landing, 0., static_cast<double>(LastIndex()));
            }
            Select(Wrap(static_cast<std::int64_t>(landing)), landing, true);
            return true;
        }
        if (dragged && current_) {
            static_cast<void>(To(*current_));
        }
        Rearm();
        return true;
    }
    return false;
}

/**
 * @brief Indicate the pointer behavior of the passive slide surface.
 * @return The current default cursor kind.
 */
CursorKind Carousel::GetDefaultCursorKind() const noexcept {
    if (drag_anchor_) {
        return CursorKind::GRABBING;
    }
    return options_.draggable_ && LastIndex() > 0 ? CursorKind::GRAB : CursorKind::AUTO;
}

/**
 * @brief Allow tab navigation to reach a keyboard-enabled carousel.
 * @return True if the control is eligible for keyboard focus.
 */
bool Carousel::AcceptsFocus() const noexcept {
    return options_.keyboard_ && LastIndex() > 0;
}

/**
 * @brief Route portable directional commands without replacing editable page controls.
 * @param event Input or control event being dispatched.
 * @return True if the input was consumed.
 */
bool Carousel::OnTextInput(const TextInputEvent& event) {
    return event.type_ == TextInputEvent::Type::COMMAND && HandleCommand(event.command_);
}

/**
 * @brief Select the prior, next or terminal index for a supported navigation key.
 * @param command Command associated with this action.
 * @return True if the event was handled.
 */
bool Carousel::HandleCommand(TextCommand command) {
    if (!options_.keyboard_ || !current_) {
        return false;
    }
    const bool vertical = options_.direction_ == CarouselDirection::VERTICAL;
    if (command == (vertical ? TextCommand::UP : TextCommand::LEFT)) {
        return Prev();
    }
    if (command == (vertical ? TextCommand::DOWN : TextCommand::RIGHT)) {
        return Next();
    }
    if (command == TextCommand::HOME) {
        return To(0);
    }
    return command == TextCommand::END && To(LastIndex());
}

}
