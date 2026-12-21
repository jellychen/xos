/**
 * @file mixer.h
 * @brief Evaluate and blend animation clips on the scene's submission thread.
 */

#ifndef NXR_RENDER_ANIMATION_MIXER_H
#define NXR_RENDER_ANIMATION_MIXER_H

#include "action.h"
#include "event.h"

#include <functional>

namespace XOS::Nerion {

/**
 * @brief Play clips in one timeline and advance them with the host's frame delta.
 * @details A mixer owns its playback bindings. Create a separate mixer for each independent
 * model instance. Call Update before recording the scene for rendering.
 */
class AnimationMixer final {
public:

    /**
     * @brief Receives a borrowed playback event after the scene's blended pose is committed.
     */
    using EventCallback = std::function<void(const AnimationEvent&)>;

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
     * @brief Receive loop and completion events, or clear the callback with an empty function.
     * @param callback Callback invoked on the thread calling Update. Copy an event to retain it.
     * @details Callbacks can control actions or replace the callback. A replacement applies to
     * later updates. Absolute seeks do not emit events.
     */
    void SetEventCallback(EventCallback callback);

    /**
     * @brief Advance playback by a finite delta in seconds.
     * @param delta Elapsed seconds, which may be negative when seeking backward.
     */
    void Update(double delta);

    /**
     * @brief Sample a specified mixer time immediately.
     * @param time Finite seconds on the mixer timeline. Each unpaused action applies its loop mode.
     * @details A warped interval uses its continuous speed ramp for deterministic seeks.
     * Seeking back into a finished action's interval samples that action again.
     */
    void SetTime(double time);

private:

    friend class AnimationAction;

    /**
     * @brief Runtime timeline and shared track bindings owned by this mixer.
     */
    std::shared_ptr<Detail::MixerState> state_;

    /**
     * @brief Holds a stable callback through dispatch even if it replaces itself.
     */
    std::shared_ptr<const EventCallback> event_callback_;
};

}  // namespace XOS::Nerion
#endif
