/**
 * @file event.h
 * @brief Observable boundaries of an animation action.
 */

#ifndef NXR_RENDER_ANIMATION_EVENT_H
#define NXR_RENDER_ANIMATION_EVENT_H

#include <cstdint>
#include <memory>

namespace XOS::Nerion {

struct AnimationClip;

/**
 * @brief Kind of playback boundary published after a mixer update.
 */
enum class AnimationEventType {
    /**
     * @brief One or more repeats or ping-pong turns occurred.
     */
    LOOP,

    /**
     * @brief A finite action reached its terminal boundary.
     */
    FINISHED,
};

/**
 * @brief Report an action's clip and the boundary it crossed in one update.
 */
struct AnimationEvent {
    /**
     * @brief Identifies the action within this mixer. Handles for this clip share one action.
     */
    std::shared_ptr<const AnimationClip> clip_;

    /**
     * @brief Boundary kind for which the event was emitted.
     */
    AnimationEventType type_{};

    /**
     * @brief Signed loop count during the update, saturated to int64_t when needed.
     * @details Zero for a terminal event.
     */
    std::int64_t loop_delta_{};

    /**
     * @brief Direction of the mixer update, +1 for forward and -1 for backward.
     */
    int direction_{};
};

}  // namespace XOS::Nerion
#endif
