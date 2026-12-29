/**
 * @file element-animation-loop.h
 * @brief Retains an element's application animation only while a loop is installed.
 */

#ifndef XOS_UI_VIEW_ANIMATION_ELEMENT_ANIMATION_LOOP_H
#define XOS_UI_VIEW_ANIMATION_ELEMENT_ANIMATION_LOOP_H

#include "../../backend/window.h"

namespace XOS::UI::Detail {

/**
 * @brief One application animation sampled from the owning window's display clock.
 */
struct ElementAnimationLoop {
    /**
     * @brief UI-thread callback; the argument is elapsed seconds since its first tick.
     */
    std::function<void(double)> update_;

    /**
     * @brief Monotonic origin shared by successive samples, including output changes.
     */
    std::optional<Window::Clock::time_point> start_;
};

}

#endif
