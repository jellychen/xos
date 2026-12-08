/**
 * @file mixer.cc
 * @brief Own a playback timeline and expose scene animation controls to the host.
 */

#include "mixer.h"
#include "mixer-state.h"

namespace XOS::Nerion {

/**
 * @brief Create a mixer with no active actions.
 */
AnimationMixer::AnimationMixer() : state_(std::make_shared<Detail::MixerState>()) {
}

/**
 * @brief Get the playback handle for a clip on this timeline.
 * @param clip Immutable clip shared with a loaded model.
 * @return Action handle that reuses existing state for the same clip.
 */
AnimationAction AnimationMixer::ClipAction(const std::shared_ptr<const AnimationClip>& clip) {
    return {*this, clip};
}

/**
 * @brief Advance the current timeline and apply the mixed scene pose.
 * @param delta Signed elapsed seconds.
 */
void AnimationMixer::Update(double delta) {
    if (state_) {
        state_->SetTime(state_->Time() + delta);
    }
}

/**
 * @brief Seek to an absolute timeline position without changing clip-local offsets.
 * @param time Frame time in seconds before wrapping by each action's own duration.
 */
void AnimationMixer::SetTime(double time) {
    if (state_) {
        state_->SetTime(time);
    }
}

}  // namespace XOS::Nerion
