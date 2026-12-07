/**
 * @file element-animation.cc
 * @brief Runs cancellable property animations on an element's native frame clock.
 */

#include "element.h"

#include "../../animation/animation-track.h"
#include "element-host.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace XOS::UI {

/**
 * @brief Adjust frame bookkeeping only when a subtree gains or loses a source.
 * @param count Number of hooks or animation groups changing ownership.
 * @param added True for registration or attachment.
 */
void Element::ChangeFrameSources(std::size_t count, bool added) noexcept {
    if (count == 0) {
        return;
    }
    for (auto* view = this; view; view = view->parent_) {
        if (added) {
            view->frame_sources_ += count;
        } else {
            view->frame_sources_ -= count;
        }
    }
}

/**
 * @brief Change subtree opacity while keeping its unmodified tiles reusable.
 * @param opacity Finite value between zero and one.
 * @return True when applied.
 */
bool Element::SetOpacity(float opacity) noexcept {
    if (!(opacity >= 0 && opacity <= 1)) {
        return false;
    }
    if (opacity_ != opacity) {
        opacity_ = opacity;
        if (parent_) {
            parent_->Invalidate();
        } else if (host_) {
            host_->Invalidate();
        }
    }
    return true;
}

/**
 * @brief Enqueue a property callback for the view's native frame clock.
 * @param duration Positive running time.
 * @param easing Timing curve.
 * @param step Callback to apply progress.
 * @param complete Optional completion callback.
 * @return Animation ID or zero for invalid input.
 */
Element::AnimationId Element::Animate(
    std::chrono::milliseconds  duration,
    Easing                     easing,
    AnimationStep              step,
    std::function<void(Element&)> complete) {
    if (!step || duration <= std::chrono::milliseconds::zero() ||
        duration > std::chrono::hours(24)) {
        return 0;
    }
    const auto id = ++next_animation_;
    const bool first = animations_.empty();
    animations_.push_back(std::make_shared<Detail::AnimationTrack>(Detail::AnimationTrack{
        id, Window::Clock::now(), duration, easing, std::move(step), std::move(complete)}));
    if (first) {
        ChangeFrameSources(1, true);
    }
    Invalidate();
    return id;
}

/**
 * @brief Interpolate opacity from the rendered value to a target value.
 * @param opacity Target opacity.
 * @param duration Positive running time.
 * @param easing Timing curve.
 * @return Animation ID or zero for invalid input.
 */
Element::AnimationId
Element::AnimateOpacity(float opacity, std::chrono::milliseconds duration, Easing easing) {
    if (!(opacity >= 0 && opacity <= 1)) {
        return 0;
    }
    return Animate(duration, easing, [from = opacity_, opacity](Element& target, double progress) {
        const auto value = static_cast<float>(std::lerp(from, opacity, progress));
        static_cast<void>(target.SetOpacity(std::clamp(value, 0.f, 1.f)));
    });
}

/**
 * @brief Drop a running track without applying its end state.
 * @param id Track identity returned by Animate.
 * @return True if a track was removed.
 */
bool Element::CancelAnimation(AnimationId id) noexcept {
    const auto removed = std::erase_if(animations_, [id](const auto& track) { return track->id_ == id; });
    if (removed != 0 && animations_.empty()) {
        ChangeFrameSources(1, false);
    }
    return removed != 0;
}

/**
 * @brief Advance tracks still owned by the view after earlier callbacks complete.
 * @param timestamp Monotonic frame time.
 * @param paced True when native display callbacks can continue the animation.
 * @return True when another native frame is needed.
 */
bool Element::AdvanceAnimations(Window::Clock::time_point timestamp, bool paced) {
    if (animations_.empty()) {
        return false;
    }
    const auto tracks = animations_;
    for (const auto& track : tracks) {
        if (std::ranges::find(animations_, track) == animations_.end()) {
            continue;
        }
        const auto duration = std::chrono::duration<double>(track->duration_);
        const auto elapsed =
            paced ? std::chrono::duration<double>(timestamp - track->start_) : duration;
        track->step_(*this, track->easing_.Evaluate(elapsed / duration));
        if (elapsed >= duration && CancelAnimation(track->id_) && track->complete_) {
            track->complete_(*this);
        }
    }
    return !animations_.empty();
}

}
