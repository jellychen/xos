/**
 * @file action.h
 * @brief A weighted playback action bound to an animation mixer.
 */

#ifndef NXR_RENDER_ANIMATION_ACTION_H
#define NXR_RENDER_ANIMATION_ACTION_H

#include "clip.h"
#include "loop.h"

#include <optional>

namespace XOS::Nerion {

class AnimationMixer;

namespace Detail {
class MixerState;
struct Playback;
}

/**
 * @brief Play a clip and configure its optional loop, pause and blend behavior.
 * @details Call Play for simple single-clip playback or PlayTogether to layer weighted clips.
 * Default actions repeat until stopped. Handles for the same clip share their settings.
 * @code
 * auto action = mixer.ClipAction(clip);
 * action.SetLoop(AnimationLoop::ONCE).SetClampWhenFinished().Play();
 * @endcode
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
     * @brief Start this clip alongside existing actions, or restart it if it has finished.
     * @return This handle for chaining. A playback still in progress keeps its time.
     */
    const AnimationAction& PlayTogether() const;

    /**
     * @brief Stop this action and restore properties no longer driven by another action.
     * @return This handle for chaining.
     */
    const AnimationAction& Stop() const;

    /**
     * @brief Configure how this action behaves at the ends of the clip.
     * @param mode Single, repeating or alternating playback.
     * @param repetitions Optional traversal count for repeating modes. Omit for unlimited loops.
     * @return This handle for chaining, for example SetLoop(AnimationLoop::ONCE).Play().
     * @details Zero is treated as one traversal. Each direction of ping-pong counts as one.
     */
    const AnimationAction& SetLoop(
        AnimationLoop           mode,
        std::optional<unsigned> repetitions = std::nullopt) const noexcept;

    /**
     * @brief Keep the terminal pose when a finite action completes.
     * @param clamp True to keep the pose. Defaults to false for an unconfigured action.
     * @return This handle for chaining.
     */
    const AnimationAction& SetClampWhenFinished(bool clamp = true) const noexcept;

    /**
     * @brief Pause this action at its current pose or resume it without jumping ahead.
     * @param paused True to freeze this action while other layers continue playing.
     * @return This handle for chaining.
     */
    const AnimationAction& SetPaused(bool paused = true) const noexcept;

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
     * @param warp Match relative clip speeds across the fade for clips with positive lengths.
     * @return This handle for chaining.
     * @details Pass true to align the speeds of loops of different lengths. The outgoing action
     * stays available for seeking with zero weight after the fade. Call Stop to release it.
     */
    const AnimationAction&
    CrossFadeTo(const AnimationAction& target, double duration, bool warp = false) const;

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
