/**
 * @file state-transition.h
 * @brief Stores timing and sampled paint for an element's interaction transition.
 */

#ifndef NXR_UI_VIEW_ANIMATION_STATE_TRANSITION_H
#define NXR_UI_VIEW_ANIMATION_STATE_TRANSITION_H

#include <array>
#include "../base/element-state.h"
#include "affine-interpolation.h"
#include "easing.h"
#include "../attr/element-state-style.h"
#include "../../backend/window.h"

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
     * @brief Residual transform velocity carried over from an interrupted spring, when present.
     */
    std::optional<AffineInterpolation::Velocity> velocity_;

    /**
     * @brief Normalized time of the most recently submitted transform sample.
     */
    double sample_time_ = 0;

    /**
     * @brief Monotonic start time of the active transition.
     */
    Window::Clock::time_point start_{};

    /**
     * @brief True while a native frame source is registered.
     */
    bool running_ = false;

    /*
     * Preserve partially displayed hover/press/focus across rapid reversals.
     */
    using Weights = std::array<float, static_cast<std::size_t>(ElementState::ERROR_STATE) + 1>;

    /**
     * @brief State contributions captured when the transition began.
     */
    Weights start_weights_{};

    /**
     * @brief Interpolated contributions used to blend the current appearance.
     */
    Weights weights_{};

    /**
     * @brief Interaction state toward which the appearance is easing.
     */
    ElementStates target_;

    /**
     * @brief Whether to use the desktop transition timing curve.
     */
    bool desktop_timing_ = false;

    /**
     * @brief Duration of the transition currently in progress.
     */
    std::chrono::milliseconds active_duration_{};
};

}

#endif
