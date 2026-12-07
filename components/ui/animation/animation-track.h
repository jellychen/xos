/**
 * @file animation-track.h
 * @brief Stores one native-frame-driven view animation.
 */

#ifndef NXR_UI_VIEW_ANIMATION_TRACK_H
#define NXR_UI_VIEW_ANIMATION_TRACK_H

#include "easing.h"
#include "../platform/window.h"

namespace XOS::UI {

class Element;

namespace Detail {

/**
 * @brief Keeps callbacks and timing alive while a property animation is being dispatched.
 */
struct AnimationTrack {
    /**
     * @brief Per-view animation identifier used by cancellation.
     */
    std::uint64_t id_;

    /**
     * @brief Monotonic start time for interpolation.
     */
    Window::Clock::time_point start_;

    /**
     * @brief Positive running time of the track.
     */
    Window::Clock::duration duration_;

    /**
     * @brief Timing function that maps elapsed fraction to progress.
     */
    Easing easing_;

    /**
     * @brief Receives the latest progress on the UI thread.
     */
    std::function<void(Element&, double)> step_;

    /**
     * @brief Invoked once after the final update when the track completes normally.
     */
    std::function<void(Element&)> complete_;
};

}
}

#endif
