/**
 * @file action.h
 * @brief A clip bound to a mixer for playback.
 */

#ifndef NXR_ANIMATION_ACTION_H
#define NXR_ANIMATION_ACTION_H

#include "clip.h"

namespace XOS::Nerion {
class AnimationMixer;

/**
 * @brief Start the bound clip while the mixer is alive.
 */
class AnimationAction final {
public:

    /**
     * @brief Bind the clip to its playback mixer.
     */
    AnimationAction(AnimationMixer& mixer, std::shared_ptr<const AnimationClip> clip);

    /**
     * @brief Start looping the clip at time zero.
     */
    void Play() const;

private:

    /**
     * @brief Non-owning reference to the mixer that produces the action.
     */
    AnimationMixer& mixer_;

    /**
     * @brief Clip retained until the action or its active playback is released.
     */
    std::shared_ptr<const AnimationClip> clip_;
};

}  // namespace XOS::Nerion
#endif
