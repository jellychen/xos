/**
 * @file loop.h
 * @brief Playback policies for an animation action.
 */

#ifndef NXR_RENDER_ANIMATION_LOOP_H
#define NXR_RENDER_ANIMATION_LOOP_H

namespace XOS::Nerion {

/**
 * @brief Pass to AnimationAction::SetLoop before or during playback.
 */
enum class AnimationLoop {
    /**
     * @brief Play one traversal of the clip.
     */
    ONCE,

    /**
     * @brief Restart from the beginning after each forward traversal.
     */
    REPEAT,

    /**
     * @brief Alternate forward and backward traversals with continuous turning points.
     */
    PING_PONG,
};

}  // namespace XOS::Nerion
#endif
