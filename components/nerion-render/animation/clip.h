/**
 * @file clip.h
 * @brief Named animation and its transform tracks.
 */

#ifndef NXR_RENDER_ANIMATION_CLIP_H
#define NXR_RENDER_ANIMATION_CLIP_H

#include "track.h"

#include <memory>

namespace XOS::Nerion {

/**
 * @brief Select how sampled animation tracks contribute to a shared pose.
 */
enum class AnimationBlendMode {
    /**
     * @brief Blend absolute poses, filling unused weight with the original pose.
     */
    NORMAL,
    /**
     * @brief Apply numeric and quaternion deltas after the absolute pose is resolved.
     */
    ADDITIVE
};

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

    /**
     * @brief How the mixer interprets these keys. Use MakeClipAdditive for absolute source keys.
     */
    AnimationBlendMode blend_mode_{AnimationBlendMode::NORMAL};
};

/**
 * @brief Create an additive clip relative to one sampled reference pose.
 * @param clip Authored absolute keys, kept available for normal playback.
 * @param referenceTime Reference time in seconds, clamped to each track's available interval.
 * @param referenceClip Optional pose source bound to the same nodes and Morph controls.
 * @return New clip for ClipAction(...).SetEffectiveWeight(...).PlayTogether().
 * @throws std::invalid_argument When the reference time or a converted key sequence is invalid.
 * @details Missing tracks in a separate reference clip keep their authored deltas. With no
 * reference clip, every nonempty track is relative to a sample of itself.
 */
[[nodiscard]] std::shared_ptr<const AnimationClip> MakeClipAdditive(
    const AnimationClip& clip,
    float                referenceTime = 0,
    const AnimationClip* referenceClip = nullptr);

}  // namespace XOS::Nerion
#endif
