/**
 * @file element-animation.cc
 * @brief Runs cancellable property animations on an element's native frame clock.
 */

#include "element.h"

#include "animation/animate.h"
#include "animation/animation-tracks.h"
#include "animation/direct-animation.h"
#include "element-children.h"
#include "element-host.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace XOS::UI {
namespace {

/**
 * @brief Locate an ID in the registry without copying the callback it owns.
 * @param tracks Animated element's track registry.
 * @param id Identity requested by the caller.
 * @return Iterator to the matching track, or to the end when not found.
 */
auto FindTrack(Detail::AnimationTracks& tracks, Element::AnimationId id) noexcept {
    const auto found = std::ranges::lower_bound(
        tracks.entries_, id, {}, [](const auto& track) { return track->id_; });
    return found != tracks.entries_.end() && (*found)->id_ == id ? found : tracks.entries_.end();
}

}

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
        const bool hadSources = view->frame_sources_ != 0;
        if (added) {
            view->frame_sources_ += count;
        } else {
            view->frame_sources_ -= count;
        }
        if (view->parent_ && hadSources != (view->frame_sources_ != 0)) {
            view->parent_->children_->frame_indices_.reset();
        }
    }
}

/**
 * @brief Change this element's own frame participation and propagate the count to ancestors.
 * @param enabled True when the component needs its frame hook.
 */
void Element::SetFrameUpdatesEnabled(bool enabled) noexcept {
    if (automatic_frame_ != enabled) {
        automatic_frame_ = enabled;
        ChangeFrameSources(1, enabled);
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
        InvalidateCompositeOpacity();
    }
    return true;
}

/**
 * @brief Damage the parent's projection of this subtree without changing its internal pixels.
 */
void Element::InvalidateCompositeOpacity() noexcept {
    if (parent_) {
        const auto damage = GetTransformedBounds(parent_->GetChildOffset(*this));
        if (decoration_ || !damage.isFinite()) {
            parent_->InvalidateAppearance();
        } else {
            parent_->InvalidatePaint(damage);
        }
    } else if (host_) {
        host_->Invalidate();
    }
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
    std::chrono::milliseconds     duration,
    Easing                        easing,
    AnimationStep                 step,
    std::function<void(Element&)> complete) {
    return Animate(
        {.duration_ = duration, .easing_ = easing}, std::move(step), std::move(complete));
}

/**
 * @brief Register a timeline and arrange its first useful render.
 * @param options Playback timing and direction.
 * @param step Callback applying each sampled progress value.
 * @param complete Optional callback invoked once after the final sample.
 * @return Stable per-element identity or zero for invalid input.
 */
Element::AnimationId Element::Animate(
    const AnimationOptions&       options,
    AnimationStep                 step,
    std::function<void(Element&)> complete) {
    return RegisterAnimation(options, std::move(step), std::move(complete), {});
}

/**
 * @brief Register a track and skip any empty leading interval when scheduling frames.
 * @param options Playback timing and direction.
 * @param step Callback applying each sample.
 * @param complete Optional normal completion callback.
 * @param firstSample Earliest drawable offset from the logical origin.
 * @return Stable identity or zero for invalid input.
 */
Element::AnimationId Element::RegisterAnimation(
    const AnimationOptions&       options,
    AnimationStep                 step,
    std::function<void(Element&)> complete,
    std::chrono::milliseconds     firstSample) {
    if (!step || !Detail::AnimationTimeline::IsValid(options) || firstSample.count() < 0 ||
        firstSample >= options.duration_ ||
        (animations_ && animations_->next_id_ == std::numeric_limits<AnimationId>::max())) {
        return 0;
    }
    if (!animations_) {
        animations_ = std::make_unique<Detail::AnimationTracks>();
    }
    const auto id    = animations_->next_id_ + 1;
    auto       track = std::make_shared<Detail::AnimationTrack>(Detail::AnimationTrack{
        id,
        Detail::AnimationTimeline(options, Window::Clock::now()),
        std::move(step),
        std::move(complete),
        firstSample});
    animations_->entries_.push_back(track);
    animations_->next_id_ = id;
    if (!track->timeline_.IsPaused()) {
        if (animations_->active_++ == 0) {
            ChangeFrameSources(1, true);
        }
        ScheduleAnimation(*track);
    }
    return id;
}

/**
 * @brief Let delayed playback sleep until the first useful native frame.
 * @param track Newly scheduled or resumed track.
 */
void Element::ScheduleAnimation(const Detail::AnimationTrack& track) noexcept {
    const auto start = track.GetFirstSample();
    if (start > Window::Clock::now() && HasDisplayClock()) {
        InvalidateAt(start);
    } else {
        InvalidateAppearance();
    }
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
    return AnimateOpacity(opacity, {.duration_ = duration, .easing_ = easing});
}

/**
 * @brief Start a managed opacity track with configurable playback.
 * @param opacity Final base opacity.
 * @param options Delay, duration and traversal settings.
 * @param complete Optional callback for normal or explicit completion.
 * @return Track ID or zero when validation fails.
 */
Element::AnimationId Element::AnimateOpacity(
    float                         opacity,
    const AnimationOptions&       options,
    std::function<void(Element&)> complete) {
    if (!(opacity >= 0 && opacity <= 1)) {
        return 0;
    }
    return AnimateProperty(
        Detail::AnimationProperty::OPACITY,
        options,
        [from = opacity_, opacity](Element& target, double progress) {
            const auto value = static_cast<float>(std::lerp(from, opacity, progress));
            static_cast<void>(target.SetOpacity(std::clamp(value, 0.f, 1.f)));
        },
        std::move(complete));
}

/**
 * @brief Interpolate the base transform without recomputing the endpoints every frame.
 * @param matrix Target local affine matrix.
 * @param duration Positive running time.
 * @param easing Timing curve.
 * @return New animation ID, or zero on invalid input.
 */
Element::AnimationId Element::AnimateTransform(
    const SkMatrix&           matrix,
    std::chrono::milliseconds duration,
    Easing                    easing) {
    return AnimateTransform(matrix, {.duration_ = duration, .easing_ = easing});
}

/**
 * @brief Start a managed transform track with configurable playback.
 * @param matrix Target affine matrix before applying the transform origin.
 * @param options Delay, duration and traversal settings.
 * @param complete Optional callback for normal or explicit completion.
 * @return Track ID or zero when validation fails.
 */
Element::AnimationId Element::AnimateTransform(
    const SkMatrix&               matrix,
    const AnimationOptions&       options,
    std::function<void(Element&)> complete) {
    if (!matrix.isFinite() || matrix.hasPerspective()) {
        return 0;
    }
    return AnimateValues({.transform_ = matrix}, options, std::move(complete));
}

/**
 * @brief Replace only the active track controlling the specified built-in property.
 * @param property Channel of the new animation.
 * @param options Playback timing and direction.
 * @param step Callback applying each sample.
 * @param complete Optional completion callback.
 * @return New animation ID or zero when scheduling failed.
 */
Element::AnimationId Element::AnimateProperty(
    Detail::AnimationProperty     property,
    const AnimationOptions&       options,
    AnimationStep                 step,
    std::function<void(Element&)> complete) {
    const auto id = Animate(options, std::move(step), std::move(complete));
    if (id != 0) {
        auto& entries             = animations_->entries_;
        entries.back()->property_ = property;
        const auto overlaps       = [id, property](const auto& track) {
            return track->id_ < id &&
                   (static_cast<unsigned>(track->property_) & static_cast<unsigned>(property)) != 0;
        };
        for (auto previous = std::ranges::find_if(entries, overlaps); previous != entries.end();
             previous      = std::ranges::find_if(entries, overlaps)) {
            CancelAnimation((*previous)->id_);
        }
    }
    return id;
}

/**
 * @brief Animate a typed group with one registered playback track.
 * @param target Shared-owned component receiving the samples.
 * @param values Valid tween endpoints.
 * @param options Playback timing for all supplied values.
 * @param complete Optional group completion callback.
 * @return Non-owning handle to the newly scheduled track.
 */
AnimationHandle Animate(
    Element&                      target,
    const AnimationValues&        values,
    const AnimationOptions&       options,
    std::function<void(Element&)> complete) {
    const auto owner = target.weak_from_this();
    if (owner.expired() || !values.IsValid()) {
        return {};
    }
    return AnimationHandle(owner, target.AnimateValues(values, options, std::move(complete)));
}

/**
 * @brief Use linear clock progress for direct transform tweens that can pass on their velocity.
 * @param values Validated endpoints and keyframes.
 * @param options Original animation timing and direction.
 * @param complete Optional completion callback.
 * @return Track identity or zero if timing was invalid or registration failed.
 */
Element::AnimationId Element::AnimateValues(
    const AnimationValues&        values,
    const AnimationOptions&       options,
    std::function<void(Element&)> complete) {
    if (!Detail::AnimationTimeline::IsValid(options)) {
        return 0;
    }
    using Detail::AnimationProperty;
    const bool                  moves    = values.HasTransform();
    const auto                  property = !values.HasOpacity() ? AnimationProperty::TRANSFORM
                                           : moves ? AnimationProperty::OPACITY_AND_TRANSFORM
                                                   : AnimationProperty::OPACITY;
    const Detail::AnimationPose current{.opacity_ = opacity_, .transform_ = GetBaseTransform()};
    if (moves && options.iterations_ == 1 && !options.reversed_) {
        const Detail::DirectAnimation* previous = nullptr;
        if (animations_ && options.easing_.IsSpring() && options.autoplay_ &&
            options.delay_.count() == 0 && values.transform_ && !values.from_transform_ &&
            values.keyframes_.GetFrames().empty()) {
            for (const auto& track : animations_->entries_) {
                if (!track->timeline_.IsPaused()) {
                    previous = track->step_.target<Detail::DirectAnimation>();
                    if (previous) {
                        break;
                    }
                }
            }
        }
        auto clock    = options;
        clock.easing_ = Easing{};
        return AnimateProperty(
            property,
            clock,
            Detail::DirectAnimation(current, values, options, previous),
            std::move(complete));
    }
    return AnimateProperty(
        property,
        Detail::AnimationTween::GetTiming(values, options),
        [tween = Detail::AnimationTween(current, values, options.easing_)](
            Element& view, double progress) {
            Detail::AnimationPose sample;
            tween.Sample(sample, progress);
            Detail::AnimationTween::Apply(view, sample);
        },
        std::move(complete));
}

/**
 * @brief Check a registry identity without affecting playback.
 * @param id Registered identity to query.
 * @return True while the track is retained.
 */
bool Element::HasAnimation(AnimationId id) const noexcept {
    return animations_ && FindTrack(*animations_, id) != animations_->entries_.end();
}

/**
 * @brief Inspect a track without changing its timing or requesting a frame.
 * @param id Registered track identity.
 * @return True for a staged or paused track that still belongs to this element.
 */
bool Element::IsAnimationPaused(AnimationId id) const noexcept {
    if (!animations_) {
        return false;
    }
    const auto found = FindTrack(*animations_, id);
    return found != animations_->entries_.end() && (*found)->timeline_.IsPaused();
}

/**
 * @brief Suspend a track and retire its frame source if it was the last active one.
 * @param id Registered track identity.
 * @return True when playback state changed.
 */
bool Element::PauseAnimation(AnimationId id) noexcept {
    if (!animations_) {
        return false;
    }
    const auto found = FindTrack(*animations_, id);
    if (found == animations_->entries_.end() || !(*found)->timeline_.Pause(Window::Clock::now())) {
        return false;
    }
    if (--animations_->active_ == 0) {
        ChangeFrameSources(1, false);
    }
    return true;
}

/**
 * @brief Resume a previously paused track without consuming the intervening wall time.
 * @param id Registered track identity.
 * @return True when the track resumed.
 */
bool Element::ResumeAnimation(AnimationId id) noexcept {
    if (!animations_) {
        return false;
    }
    const auto found = FindTrack(*animations_, id);
    if (found == animations_->entries_.end() || !(*found)->timeline_.Resume(Window::Clock::now())) {
        return false;
    }
    if (animations_->active_++ == 0) {
        ChangeFrameSources(1, true);
    }
    ScheduleAnimation(**found);
    return true;
}

/**
 * @brief Apply a requested playhead position without delivering completion or resuming playback.
 * @param id Registered track identity.
 * @param position Requested logical time.
 * @return True when the track sampled the requested position.
 */
bool Element::SeekAnimation(AnimationId id, std::chrono::duration<double, std::milli> position) {
    if (!animations_) {
        return false;
    }
    const auto found = FindTrack(*animations_, id);
    if (found == animations_->entries_.end()) {
        return false;
    }
    const auto track    = *found;
    const auto progress = track->timeline_.Seek(position, Window::Clock::now());
    if (!progress) {
        return false;
    }
    track->sampled_.reset();
    if (!track->timeline_.IsPaused()) {
        ScheduleAnimation(*track);
    }
    track->step_(*this, *progress);
    return true;
}

/**
 * @brief Resolve the total duration through the live track registry.
 * @param id Registered animation identity.
 * @return Total finite duration when the track is still available.
 */
std::optional<std::chrono::milliseconds> Element::GetAnimationDuration(
    AnimationId id) const noexcept {
    if (!animations_) {
        return {};
    }
    const auto found = FindTrack(*animations_, id);
    return found == animations_->entries_.end() ? std::nullopt : (*found)->timeline_.GetDuration();
}

/**
 * @brief Account for a newly active frame source and replay the original start pose.
 * @param id Registered track identity.
 * @return True when the track restarted.
 */
bool Element::RestartAnimation(AnimationId id) {
    if (!animations_) {
        return false;
    }
    const auto found = FindTrack(*animations_, id);
    if (found == animations_->entries_.end()) {
        return false;
    }
    const auto track = *found;
    if (track->timeline_.IsPaused() && animations_->active_++ == 0) {
        ChangeFrameSources(1, true);
    }
    const auto progress = track->timeline_.Restart(Window::Clock::now());
    track->sampled_.reset();
    ScheduleAnimation(*track);
    track->step_(*this, progress);
    return true;
}

/**
 * @brief Settle a track immediately, removing it before calling application code.
 * @param id Registered track identity, including a paused track.
 * @return True when the target endpoint was delivered.
 */
bool Element::FinishAnimation(AnimationId id) {
    if (!animations_) {
        return false;
    }
    const auto found = FindTrack(*animations_, id);
    if (found == animations_->entries_.end()) {
        return false;
    }
    const auto self     = weak_from_this().lock();
    const auto track    = *found;
    const auto progress = track->timeline_.Finish(Window::Clock::now());
    CancelAnimation(id);
    track->step_(*this, progress);
    if (track->complete_) {
        track->complete_(*this);
    }
    return true;
}

/**
 * @brief Drop a running track without applying its end state.
 * @param id Track identity returned by Animate.
 * @return True if a track was removed.
 */
bool Element::CancelAnimation(AnimationId id) noexcept {
    if (!animations_) {
        return false;
    }
    const auto found = FindTrack(*animations_, id);
    if (found == animations_->entries_.end()) {
        return false;
    }
    const auto retired = *found;
    animations_->entries_.erase(found);
    if (!retired->timeline_.IsPaused() && --animations_->active_ == 0) {
        ChangeFrameSources(1, false);
    }
    return true;
}

/**
 * @brief Advance tracks still owned by the view after earlier callbacks complete.
 * @param timestamp Monotonic frame time.
 * @param paced True when native display callbacks can continue the animation.
 * @return True when another native frame is needed.
 */
bool Element::AdvanceAnimations(Window::Clock::time_point timestamp, bool paced) {
    const auto& entries = animations_->entries_;
    const auto  last    = entries.back()->id_;
    std::size_t index   = 0;
    while (index < entries.size()) {
        // Hold only the active callback alive. Tracks added by callbacks start next frame.
        const auto track = entries[index];
        if (track->id_ > last) {
            break;
        }
        if (const auto sample = !paced || (timestamp >= track->GetFirstSample() &&
                                           track->sampled_ != timestamp)
                                    ? track->timeline_.Sample(timestamp, paced)
                                    : std::nullopt) {
            track->sampled_ = timestamp;
            track->step_(*this, sample->progress_);
            // A callback may seek or restart its own track, including at the old endpoint.
            if (sample->final_ && track->sampled_ == timestamp && !track->timeline_.IsPaused() &&
                CancelAnimation(track->id_) && track->complete_) {
                track->complete_(*this);
            }
        }
        if (index < entries.size() && entries[index] == track) {
            ++index;
        } else {
            // A callback can cancel any track and move the next surviving one to another slot.
            const auto next = std::ranges::upper_bound(
                entries, track->id_, {}, [](const auto& value) { return value->id_; });
            index = static_cast<std::size_t>(next - entries.begin());
        }
    }
    if (animations_->active_ == 0) {
        return false;
    }
    if (!paced) {
        // Only new or newly resumed tracks can still be eligible without a display clock.
        InvalidateAt(timestamp);
        return false;
    }
    auto next = Window::Clock::time_point::max();
    for (const auto& track : entries) {
        if (!track->timeline_.IsPaused()) {
            const auto start = track->GetFirstSample();
            if (start <= timestamp) {
                return true;
            }
            next = std::min(next, start);
        }
    }
    InvalidateAt(next);
    return false;
}

}
