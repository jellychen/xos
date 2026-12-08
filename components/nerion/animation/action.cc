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
    AnimationMixer& mixer, const std::shared_ptr<const AnimationClip>& clip) {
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
 * @brief Set the action's immediate multiplier and release its scheduled fade.
 * @param weight Finite, nonnegative animation contribution.
 * @return This handle for chaining.
 */
const AnimationAction& AnimationAction::SetEffectiveWeight(float weight) const {
    if (!std::isfinite(weight) || weight < 0) {
        throw std::invalid_argument("Animation action weight must be finite and nonnegative");
    }
    playback_->weight_ = weight;
    playback_->fade_.reset();
    return *this;
}

/**
 * @brief Schedule a non-warped crossfade for two actions on the same timeline.
 * @param target Handle for the incoming clip on this mixer.
 * @param duration Finite transition length in seconds.
 * @return The outgoing action handle for chaining.
 */
const AnimationAction& AnimationAction::CrossFadeTo(
    const AnimationAction& target, double duration) const {
    const auto mixer = mixer_.lock();
    if (!mixer || mixer != target.mixer_.lock() || !std::isfinite(duration) || duration < 0) {
        throw std::invalid_argument("A crossfade requires one live mixer and a finite duration");
    }
    mixer->CrossFade(playback_, target.playback_, duration);
    return *this;
}

}  // namespace XOS::Nerion
