/**
 * @file animation-track.h
 * @brief Stores one native-frame-driven view animation.
 */

#ifndef NXR_UI_VIEW_ANIMATION_TRACK_H
#define NXR_UI_VIEW_ANIMATION_TRACK_H

#include "animation-handle.h"
#include "animation-timeline.h"

#include <functional>
#include <optional>

namespace XOS::UI {

class Element;

namespace Detail {

/**
 * @brief Identifies the set of base properties controlled by a managed track.
 */
enum class AnimationProperty {
    /**
     * @brief Unnamed caller-supplied callback, independently cancellable by ID.
     */
    CUSTOM = 0,

    /**
     * @brief Base opacity interpolation.
     */
    OPACITY = 1,

    /**
     * @brief Base affine matrix interpolation.
     */
    TRANSFORM = 2,

    /**
     * @brief Opacity and transform sharing one playback track.
     */
    OPACITY_AND_TRANSFORM = 3,

    /**
     * @brief Width animation property for the animation track.
     */
    WIDTH = 4,

    /**
     * @brief Height animation property for the animation track.
     */
    HEIGHT = 8,
};

/**
 * @brief Keeps callbacks and timing alive while a property animation is being dispatched.
 */
struct AnimationTrack {
    /**
     * @brief Per-view animation identifier used by cancellation.
     */
    std::uint64_t id_;

    /**
     * @brief Playback time and timing curve for this track.
     */
    AnimationTimeline timeline_;

    /**
     * @brief Receives the latest progress on the UI thread.
     */
    std::function<void(Element&, double)> step_;

    /**
     * @brief Invoked once after the final update when the track completes normally.
     */
    std::function<void(Element&)> complete_;

    /**
     * @brief Initial span without clips, skipped during automatic playback.
     */
    std::chrono::milliseconds first_sample_{};

    /**
     * @brief ID of the property controlled by a built-in track.
     */
    AnimationProperty property_ = AnimationProperty::CUSTOM;

    /**
     * @brief Only observers allocate storage. The live callback may unsubscribe or stop itself.
     */
    std::shared_ptr<const AnimationStateCallback> observer_;

    /**
     * @brief Monotonic state version used to distinguish repeated playback notifications.
     */
    std::uint64_t state_revision_ = 0;

    /**
     * @brief Last automatic sample. Extra native exposures can reuse the same pose.
     */
    std::optional<std::chrono::steady_clock::time_point> sampled_;

    /**
     * @brief Find when the track can first affect a property during automatic playback.
     * @return Monotonic time of the first drawable sample.
     */
    [[nodiscard]] std::chrono::steady_clock::time_point GetFirstSample() const noexcept {
        return timeline_.GetStart() + first_sample_;
    }
};
}
}

#endif
