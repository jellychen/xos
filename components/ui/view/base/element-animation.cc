/**
 * @file element-animation.cc
 * @brief Runs cancellable property animations on an element's native frame clock.
 */

#include "element.h"

#include "../animation/animate.h"
#include "../animation/animation-tracks.h"
#include "../animation/direct-animation.h"
#include "../animation/timeline-membership.h"
#include "../../renderer/tile/tile-cache.h"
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
    const auto id = RegisterAnimation(options, std::move(step), std::move(complete), {});
    AnnounceAnimation(id);
    return id;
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
    if (!step || !CanStartAnimation() || !Detail::AnimationTimeline::IsValid(options) ||
        firstSample.count() < 0 || firstSample >= options.duration_ ||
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
    /*
     * Publish property ownership before a listener can replace this track.
     */
    const auto self = weak_from_this().lock();
    const auto id   = RegisterAnimation(options, std::move(step), std::move(complete), {});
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
        AnnounceAnimation(id);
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
 * @brief Snapshot the animated properties before changing playback.
 * @param values Values.
 * @return Snapshot of the current presentation values.
 */
Detail::AnimationPose Element::CaptureAnimationPose(const AnimationValues& values) const noexcept {
    Detail::AnimationPose pose;
    if (values.HasOpacity()) {
        pose.opacity_ = opacity_;
    }
    if (values.HasTransform()) {
        pose.transform_ = GetBaseTransform();
    }

    /*
     * Reversing between ticks must not feed the snapped display rectangle back into Yoga.
     * Resolve relative and automatic lengths once, before replacing them with point values.
     */
    const auto dimension = [](YGValue style, float measured) {
        if (style.unit == YGUnitPoint) {
            return style.value;
        }
        return std::isfinite(measured) ? std::max(0.f, measured) : 0.f;
    };
    if (values.HasWidth()) {
        pose.width_ = dimension(YGNodeStyleGetWidth(node_), YGNodeLayoutGetWidth(node_));
    }
    if (values.HasHeight()) {
        pose.height_ = dimension(YGNodeStyleGetHeight(node_), YGNodeLayoutGetHeight(node_));
    }
    return pose;
}

/**
 * @brief Use linear clock progress for direct transform tweens that can pass on their velocity.
 * @param values Validated endpoints and keyframes.
 * @param options Original animation timing and direction.
 * @param complete Optional completion callback.
 * @param rotation Rotation applied to the content.
 * @param update Update.
 * @return Track identity or zero if timing was invalid or registration failed.
 */
Element::AnimationId Element::AnimateValues(
    const AnimationValues&        values,
    const AnimationOptions&       options,
    std::function<void(Element&)> complete,
    std::optional<double>         rotation,
    AnimationStep                 update) {
    if (!Detail::AnimationTimeline::IsValid(options)) {
        return 0;
    }
    using Detail::AnimationProperty;
    const bool moves = values.HasTransform();
    unsigned   mask  = 0;
    if (values.HasOpacity()) {
        mask |= static_cast<unsigned>(AnimationProperty::OPACITY);
    }
    if (moves) {
        mask |= static_cast<unsigned>(AnimationProperty::TRANSFORM);
    }
    if (values.HasWidth()) {
        mask |= static_cast<unsigned>(AnimationProperty::WIDTH);
    }
    if (values.HasHeight()) {
        mask |= static_cast<unsigned>(AnimationProperty::HEIGHT);
    }
    const auto property = static_cast<AnimationProperty>(mask);
    const auto current  = CaptureAnimationPose(values);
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
            Detail::DirectAnimation(
                current, values, options, previous, rotation, std::move(update)),
            std::move(complete));
    }
    return AnimateProperty(
        property,
        Detail::AnimationTween::GetTiming(values, options),
        [tween  = Detail::AnimationTween(current, values, options.easing_, rotation),
         update = std::move(update)](Element& view, double progress) {
            Detail::AnimationPose sample;
            tween.Sample(sample, progress);
            Detail::AnimationTween::Apply(view, sample);
            if (update) {
                update(view, progress);
            }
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
    NotifyAnimation(*found, AnimationState::PAUSED);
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
    NotifyAnimation(*found, AnimationState::RUNNING);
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
    const auto now      = Window::Clock::now();
    const auto progress = track->timeline_.Seek(position, now);
    if (!progress) {
        return false;
    }
    track->sampled_ = now;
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
    const auto now      = Window::Clock::now();
    const auto progress = track->timeline_.Restart(now);
    track->sampled_     = now;
    ScheduleAnimation(*track);
    track->step_(*this, progress);
    AnnounceAnimation(id);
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
    TakeAnimation(id);
    track->step_(*this, progress);
    NotifyAnimation(track, AnimationState::COMPLETED);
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
    const auto track = TakeAnimation(id);
    if (!track) {
        return false;
    }
    NotifyAnimation(track, AnimationState::CANCELLED);
    return true;
}

/**
 * @brief Detach an animation track from the active collection by identity.
 * @param id Animation identity assigned at creation.
 * @return Detached track, or null if it is no longer active.
 */
std::shared_ptr<Detail::AnimationTrack> Element::TakeAnimation(AnimationId id) noexcept {
    if (!animations_) {
        return {};
    }
    const auto found = FindTrack(*animations_, id);
    if (found == animations_->entries_.end()) {
        return {};
    }
    const auto retired = *found;
    animations_->entries_.erase(found);
    if (!retired->timeline_.IsPaused() && --animations_->active_ == 0) {
        ChangeFrameSources(1, false);
    }
    return retired;
}

/**
 * @brief Check whether the element can start animation.
 * @return True when the element can start animation.
 */
bool Element::CanStartAnimation() const noexcept {
    for (const auto* view = this; view; view = view->parent_) {
        if (!view->IsPresented() || view->stopping_animations_) {
            return false;
        }
        if (view->host_ && view->host_->GetWindow()->IsClosed()) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Stop tracks that no longer have a live target.
 */
void Element::RetireAnimations() noexcept {
    if (animation_loop_) {
        SetAnimationLoop({});
    }
    if (state_transition_) {
        StopStateTransition();
    }
    while (animations_ && !animations_->entries_.empty()) {
        CancelAnimation(animations_->entries_.back()->id_);
    }
    while (timeline_entry_) {
        timeline_entry_->Retire();
    }
    OnAnimationsStopped();
}

/**
 * @brief Stop this view's animations and loop at their current pose, including paused tracks.
 */
void Element::StopAnimations() noexcept {
    if (stopping_animations_) {
        return;
    }
    const auto self      = weak_from_this().lock();
    stopping_animations_ = true;
    RetireAnimations();
    stopping_animations_ = false;
}

/**
 * @brief Cancel active animations on the element and its descendants.
 * @param releaseTiles Release tiles.
 */
void Element::StopAnimationTree(bool releaseTiles) noexcept {
    const auto self = weak_from_this().lock();

    /*
     * A cancellation callback can hide or remove its owner during StopAnimations().
     * Its own registry is already draining, but its children still need retiring.
     */
    const bool draining = std::exchange(stopping_animations_, true);
    if (releaseTiles && tile_cache_) {
        tile_cache_->ReleaseBacking();
    }
    if (!draining) {
        RetireAnimations();
    }

    /*
     * Cancellation callbacks may move siblings or rebuild the entire subtree.
     */
    if (const auto snapshot = children_) {
        for (const auto& child : snapshot->order_) {
            if (child->parent_ == this) {
                child->StopAnimationTree(releaseTiles);
            }
        }
    }
    stopping_animations_ = draining;
}

/**
 * @brief Deliver the initial animation state to registered observers.
 * @param id Animation identity assigned at creation.
 */
void Element::AnnounceAnimation(AnimationId id) noexcept {
    if (!id || !animations_) {
        return;
    }
    const auto found = FindTrack(*animations_, id);
    if (found == animations_->entries_.end()) {
        return;
    }
    NotifyAnimation(
        *found, (*found)->timeline_.IsPaused() ? AnimationState::PAUSED : AnimationState::RUNNING);
}

namespace {
/**
 * @brief Notify the animation listener of a playback state transition.
 * @param observer Listener for subsequent state changes.
 * @param state State to apply.
 */
void DeliverState(
    const std::shared_ptr<const AnimationStateCallback>& observer,
    AnimationState                                       state) noexcept {
    if (!observer) {
        return;
    }
    try {
        (*observer)(state);
    } catch (...) {
        /*
         * An observer cannot interrupt tree teardown or frame-source bookkeeping.
         */
    }
}
}

/**
 * @brief Attach a state observer to a tracked animation by identity.
 * @param id Animation identity assigned at creation.
 * @param callback Handler for subsequent notifications.
 * @return True if the operation succeeds.
 */
bool Element::ObserveAnimation(AnimationId id, AnimationStateCallback callback) {
    if (!animations_) {
        return false;
    }
    const auto found = FindTrack(*animations_, id);
    if (found == animations_->entries_.end()) {
        return false;
    }
    const auto track = *found;
    auto       observer =
        callback ? std::make_shared<const AnimationStateCallback>(std::move(callback)) : nullptr;
    track->observer_ = observer;
    DeliverState(
        observer, track->timeline_.IsPaused() ? AnimationState::PAUSED : AnimationState::RUNNING);
    return true;
}

/**
 * @brief Deliver a playback state change for one animation track.
 * @param entry Directory item being examined.
 * @param state State to apply.
 */
void Element::NotifyAnimation(
    const std::shared_ptr<Detail::AnimationTrack>& entry,
    AnimationState                                 state) noexcept {
    /*
     * Never keep a registry iterator or vector reference across user callbacks.
     */
    const auto track    = entry;
    const auto observer = track->observer_;
    const auto revision = ++track->state_revision_;
    const auto self     = weak_from_this().lock();
    DeliverState(observer, state);
    if (track->state_revision_ != revision || !self) {
        return;
    }
    constexpr std::string_view names[]{"running", "paused", "completed", "cancelled"};
    try {
        EmitEvent("animation-state", names[static_cast<unsigned>(state)]);
    } catch (...) {
        /*
         * A throwing event handler must not prevent the other tracks being released.
         */
    }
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
        /*
         * Hold only the active callback alive. Tracks added by callbacks start next frame.
         */
        const auto track = entries[index];
        if (track->id_ > last) {
            break;
        }
        if (const auto sample = !paced || (timestamp >= track->GetFirstSample() &&
                                           (!track->sampled_ || *track->sampled_ < timestamp))
                                    ? track->timeline_.Sample(timestamp, paced)
                                    : std::nullopt) {
            track->sampled_ = timestamp;
            track->step_(*this, sample->progress_);

            /*
             * A callback may seek or restart its own track, including at the old endpoint.
             */
            if (sample->final_ && track->sampled_ == timestamp && !track->timeline_.IsPaused() &&
                TakeAnimation(track->id_)) {
                NotifyAnimation(track, AnimationState::COMPLETED);
                if (track->complete_) {
                    track->complete_(*this);
                }
            }
        }
        if (index < entries.size() && entries[index] == track) {
            ++index;
        } else {
            /*
             * A callback can cancel any track and move the next surviving one to another slot.
             */
            const auto next = std::ranges::upper_bound(
                entries, track->id_, {}, [](const auto& value) { return value->id_; });
            index = static_cast<std::size_t>(next - entries.begin());
        }
    }
    if (animations_->active_ == 0) {
        return false;
    }
    if (!paced) {
        /*
         * Only new or newly resumed tracks can still be eligible without a display clock.
         */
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
