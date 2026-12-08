/**
 * @file mixer-state.h
 * @brief Cache animation bindings and own the active playback timeline.
 */

#ifndef NXR_ANIMATION_MIXER_STATE_H
#define NXR_ANIMATION_MIXER_STATE_H

#include "morph-blend.h"
#include "playback.h"
#include "transform-blend.h"

#include <map>

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve tracks to stable accumulators on activation, then blend without per-frame lookup.
 */
class MixerState final {
public:

    /**
     * @brief Get the action state shared by handles for a particular clip.
     * @param clip Immutable source clip.
     * @return Owner of the existing or freshly allocated state.
     */
    [[nodiscard]] std::shared_ptr<Playback> Bind(const std::shared_ptr<const AnimationClip>& clip);

    /**
     * @brief Begin or restart playback and commit the first frame.
     * @param action Playback state obtained from this mixer.
     * @param together Keep other actions and preserve the clock when true.
     */
    void Play(const std::shared_ptr<Playback>& action, bool together);

    /**
     * @brief Stop one action and immediately resample any remaining layers.
     * @param action State to remove from the active timeline.
     */
    void Stop(const std::shared_ptr<Playback>& action);

    /**
     * @brief Schedule complementary weight ramps on the shared timeline.
     * @param source Running outgoing action.
     * @param target Incoming action or an already running layer.
     * @param duration Finite, nonnegative duration in seconds.
     */
    void CrossFade(const std::shared_ptr<Playback>& source,
                   const std::shared_ptr<Playback>& target, double duration);

    /**
     * @brief Return the current unwrapped timeline position in seconds.
     * @return Time shared by all action ramps and loop clocks.
     */
    [[nodiscard]] double Time() const noexcept {
        return time_;
    }

    /**
     * @brief Seek and evaluate all active actions at a common mixer time.
     * @param time Finite timeline position in seconds.
     */
    void SetTime(double time);

private:

    /**
     * @brief Validate and register tracks, capturing first-use property values.
     * @param action State to attach at the current clock time.
     */
    void Activate(const std::shared_ptr<Playback>& action);

    /**
     * @brief Release the bindings claimed by one action without committing node state yet.
     * @param action Detached or partially bound state whose claims are being removed.
     */
    void Unbind(Playback& action) noexcept;

    /**
     * @brief Reset accumulators, evaluate active tracks and publish one value per property.
     */
    void Sample();

    /**
     * @brief Weak cache keyed by clip identity. Handles and active actions own their state.
     */
    std::map<const AnimationClip*, std::weak_ptr<Playback>> cache_;
    /**
     * @brief Active actions in evaluation order, including zero-weight actions used for seeking.
     */
    std::vector<std::shared_ptr<Playback>> active_;
    /**
     * @brief Stable translation, rotation and scale accumulators grouped by weak node owner.
     */
    std::map<std::weak_ptr<Object3D>, std::array<TransformBlend, 3>, std::owner_less<>> transforms_;
    /**
     * @brief Stable accumulators for shared and sparse Morph influence tracks.
     */
    std::map<std::weak_ptr<MorphWeights>, MorphBlend, std::owner_less<>> morphs_;
    /**
     * @brief Unwrapped clock in seconds. Every action subtracts its own activation time.
     */
    double time_{};
};

}  // namespace XOS::Nerion::Detail
#endif
