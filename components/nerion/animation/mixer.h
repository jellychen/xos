/**
 * @file mixer.h
 * @brief Evaluate and blend animation clips on the scene's submission thread.
 */

#ifndef NXR_ANIMATION_MIXER_H
#define NXR_ANIMATION_MIXER_H

#include "action.h"

namespace XOS::Nerion {

/**
 * @brief Play clips in one timeline and advance them with the host's frame delta.
 * @details A mixer owns its playback bindings. Create a separate mixer for each independent
 * model instance. Call Update before recording the scene for rendering.
 */
class AnimationMixer final {
public:

    /**
     * @brief Start an empty mixer with a timeline at zero.
     */
    AnimationMixer();

    /**
     * @brief A timeline and its bound actions have a single mixer owner.
     */
    AnimationMixer(const AnimationMixer&) = delete;

    /**
     * @brief Keep action ownership tied to this timeline.
     */
    AnimationMixer& operator=(const AnimationMixer&) = delete;

    /**
     * @brief Transfer the timeline while leaving its existing action handles usable.
     */
    AnimationMixer(AnimationMixer&&) noexcept = default;

    /**
     * @brief Release this timeline and adopt another mixer's active bindings.
     */
    AnimationMixer& operator=(AnimationMixer&&) noexcept = default;

    /**
     * @brief Bind a clip selected from an asset's animations.
     * @param clip Immutable clip targeting the model's scene objects.
     * @return Handle sharing settings with other live handles for this clip.
     */
    [[nodiscard]] AnimationAction ClipAction(const std::shared_ptr<const AnimationClip>& clip);

    /**
     * @brief Advance playback by a finite delta in seconds.
     * @param delta Elapsed seconds, which may be negative when seeking backward.
     */
    void Update(double delta);

    /**
     * @brief Sample a specified mixer time immediately.
     * @param time Finite seconds on the mixer timeline. Each action wraps at its clip duration.
     */
    void SetTime(double time);

private:

    friend class AnimationAction;

    /**
     * @brief Runtime timeline and shared track bindings owned by this mixer.
     */
    std::shared_ptr<Detail::MixerState> state_;
};

}  // namespace XOS::Nerion
#endif
