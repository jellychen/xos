/**
 * @file action.h
 * @brief A weighted playback action bound to an animation mixer.
 */

#ifndef NXR_ANIMATION_ACTION_H
#define NXR_ANIMATION_ACTION_H

#include "clip.h"

namespace XOS::Nerion {

class AnimationMixer;

namespace Detail {
class MixerState;
struct Playback;
}

/**
 * @brief Control a repeating clip. Repeated handles for one clip share its action state.
 * @details Call Play for simple single-clip playback or PlayTogether to layer weighted clips.
 * Update the mixer after editing weights to evaluate the new pose.
 */
class AnimationAction final {
public:

    /**
     * @brief Bind the clip to its playback mixer.
     * @param mixer Mixer that owns the timeline and active actions.
     * @param clip Immutable clip whose tracks drive the scene.
     */
    AnimationAction(AnimationMixer& mixer, const std::shared_ptr<const AnimationClip>& clip);

    /**
     * @brief Start this clip at time zero and stop the mixer's other actions.
     * @return This handle for chaining.
     */
    const AnimationAction& Play() const;

    /**
     * @brief Start this clip alongside existing actions, beginning at the current mixer time.
     * @return This handle for chaining. An already running action keeps its time.
     */
    const AnimationAction& PlayTogether() const;

    /**
     * @brief Stop this action and restore properties no longer driven by another action.
     * @return This handle for chaining.
     */
    const AnimationAction& Stop() const;

    /**
     * @brief Replace this action's effective weight and cancel its pending fade.
     * @param weight Finite nonnegative value. Zero retains the action without contributing.
     * @return This handle for chaining.
     */
    const AnimationAction& SetEffectiveWeight(float weight) const;

    /**
     * @brief Blend from this running clip to another clip on the same mixer.
     * @param target Incoming action. Starts at local time zero if it was idle.
     * @param duration Finite nonnegative duration in seconds. Zero switches immediately.
     * @return This handle for chaining.
     * @details Each action retains its speed. The outgoing action stays available for seeking
     * with zero weight after the fade. Call Stop when its timeline is no longer needed.
     */
    const AnimationAction& CrossFadeTo(const AnimationAction& target, double duration) const;

private:

    /**
     * @brief Timeline borrowed while the corresponding mixer exists.
     */
    std::weak_ptr<Detail::MixerState> mixer_;

    /**
     * @brief Clip and settings retained by this handle and any active playback.
     */
    std::shared_ptr<Detail::Playback> playback_;
};

}  // namespace XOS::Nerion
#endif
