/**
 * @file state-transition.h
 * @brief Stores timing and sampled paint for an element's interaction transition.
 */

#ifndef NXR_UI_ANIMATION_STATE_TRANSITION_H
#define NXR_UI_ANIMATION_STATE_TRANSITION_H

#include "affine-interpolation.h"
#include "easing.h"
#include "../attr/element-state-style.h"
#include "../platform/window.h"

namespace XOS::UI::Detail {

/**
 * @brief Per-element transition storage allocated only for configured elements.
 */
struct StateTransition {
    /**
     * @brief Duration of each interaction change.
     */
    std::chrono::milliseconds duration_;

    /**
     * @brief Timing curve applied to the elapsed fraction.
     */
    Easing easing_;

    /**
     * @brief Values visible when the current transition was started or interrupted.
     */
    ElementStateStyle from_;

    /**
     * @brief Resolved values for the destination interaction state.
     */
    ElementStateStyle to_;

    /**
     * @brief Last frame's overrides for the properties currently interpolating.
     */
    ElementStateStyle current_;

    /**
     * @brief Prepared transform interpolation, when the resolved matrices differ.
     */
    std::optional<AffineInterpolation> transform_;

    /**
     * @brief Monotonic start time of the active transition.
     */
    Window::Clock::time_point start_{};

    /**
     * @brief True while a native frame source is registered.
     */
    bool running_ = false;
};

}

#endif
