/**
 * @file mixer.h
 * @brief Evaluate animation clips on the scene's render submission thread.
 */

#ifndef NXR_ANIMATION_MIXER_H
#define NXR_ANIMATION_MIXER_H

#include "action.h"

namespace XOS::Nerion {

/**
 * @brief Play a looping clip and advance it with the host's frame delta.
 */
class AnimationMixer final {
public:

    /**
     * @brief Bind a clip selected from an asset's animations.
     */
    [[nodiscard]] AnimationAction ClipAction(std::shared_ptr<const AnimationClip> clip);

    /**
     * @brief Advance playback by a finite delta in seconds.
     */
    void Update(double delta);

    /**
     * @brief Sample a specified time immediately, wrapping at the clip duration.
     */
    void SetTime(double time);

private:

    friend class AnimationAction;

    /**
     * @brief Clip currently driving the nodes.
     */
    std::shared_ptr<const AnimationClip> active_;

    /**
     * @brief Current wrapped playback time in seconds.
     */
    double time_{};
};

}  // namespace XOS::Nerion
#endif
