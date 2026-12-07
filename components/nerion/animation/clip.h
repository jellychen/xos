/**
 * @file clip.h
 * @brief Named animation and its transform tracks.
 */

#ifndef NXR_ANIMATION_CLIP_H
#define NXR_ANIMATION_CLIP_H

#include "track.h"

namespace XOS::Nerion {

/**
 * @brief An animation clip that can be played by an AnimationMixer.
 */
struct AnimationClip {
    /**
     * @brief Name from the asset.
     */
    std::string name_;

    /**
     * @brief Total playback duration in seconds.
     */
    float duration_{};

    /**
     * @brief Transform channels evaluated by the mixer.
     */
    std::vector<AnimationTrack> tracks_;
};

}  // namespace XOS::Nerion
#endif
