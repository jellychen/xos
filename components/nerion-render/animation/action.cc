/**
 * @file action.cc
 * @brief Control a clip's participation in an animation timeline.
 */

#include "action.h"
#include "mixer.h"
#include "mixer-state.h"

#include <cmath>
#include <stdexcept>

namespace XOS::Nerion {

/**
 * @brief Bind or reuse a clip's playback state on the supplied mixer.
 * @param mixer Owner of the active timeline.
 * @param clip Immutable source clip.
 */
AnimationAction::AnimationAction(
    AnimationMixer&                             mixer,
    const std::shared_ptr<const AnimationClip>& clip) {
    if (!mixer.state_) {
        // A moved-from mixer can start a new independent timeline.
        mixer.state_ = std::make_shared<Detail::MixerState>();
    }
    mixer_    = mixer.state_;
    playback_ = mixer.state_->Bind(clip);
}

/**
 * @brief Sample this clip from time zero and release the other active layers.
 * @return This handle for chaining.
 */
const AnimationAction& AnimationAction::Play() const {
    if (const auto mixer = mixer_.lock()) {
        mixer->Play(playback_, false);
    }
    return *this;
}

/**
 * @brief Add this clip at the current mixer time if it is idle.
 * @return This handle for chaining.
 */
const AnimationAction& AnimationAction::PlayTogether() const {
    if (const auto mixer = mixer_.lock()) {
        mixer->Play(playback_, true);
    }
    return *this;
}

/**
 * @brief Release this action and let other active clips retain their shared bindings.
 * @return This handle for chaining.
 */
const AnimationAction& AnimationAction::Stop() const {
    if (const auto mixer = mixer_.lock()) {
        mixer->Stop(playback_);
    }
    return *this;
}

/**
 * @brief Update the clip's loop mode and optional traversal count.
 * @param mode Loop policy to use on the next mixer update.
 * @param repetitions Traversal limit for repeating modes, or empty for an unlimited interval.
 * @return This handle for chaining.
 */
const AnimationAction& AnimationAction::SetLoop(
    AnimationLoop           mode,
    std::optional<unsigned> repetitions) const noexcept {
    if (playback_) {
        playback_->clock_.SetLoop(mode, repetitions);
    }
    return *this;
}

/**
 * @brief Select whether this finite action holds its final pose.
 * @param clamp True to keep the terminal sample in the mix.
 * @return This handle for chaining.
 */
const AnimationAction& AnimationAction::SetClampWhenFinished(bool clamp) const noexcept {
    if (playback_) {
        playback_->clock_.SetClampWhenFinished(clamp);
    }
    return *this;
}

/**
 * @brief Freeze or resume the current action without changing other actions' clocks.
 * @param paused Requested pause state.
 * @return This handle for chaining.
 */
const AnimationAction& AnimationAction::SetPaused(bool paused) const noexcept {
    if (const auto mixer = mixer_.lock()) {
        playback_->clock_.SetPaused(paused, mixer->Time(), playback_->clip_->duration_);
    }
    return *this;
}

/**
 * @brief Set the action's immediate multiplier and release its scheduled fade.
 * @param weight Finite, nonnegative animation contribution.
 * @return This handle for chaining.
 */
const AnimationAction& AnimationAction::SetEffectiveWeight(float weight) const {
    if (!std::isfinite(weight) || weight < 0) {
        throw std::invalid_argument("Animation action weight must be finite and nonnegative");
    }
    if (playback_) {
        playback_->weight_ = weight;
        playback_->fade_.reset();
    }
    return *this;
}

/**
 * @brief Schedule a crossfade for two actions on the same timeline.
 * @param target Handle for the incoming clip on this mixer.
 * @param duration Finite transition length in seconds.
 * @param warp Whether to ramp action speeds according to the two clip lengths.
 * @return The outgoing action handle for chaining.
 */
const AnimationAction&
AnimationAction::CrossFadeTo(const AnimationAction& target, double duration, bool warp) const {
    const auto mixer = mixer_.lock();
    if (!mixer || mixer != target.mixer_.lock() || !std::isfinite(duration) || duration < 0) {
        throw std::invalid_argument("A crossfade requires one live mixer and a finite duration");
    }
    mixer->CrossFade(playback_, target.playback_, duration, warp);
    return *this;
}

}  // namespace XOS::Nerion
