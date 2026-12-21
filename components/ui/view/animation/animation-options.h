/**
 * @file animation-options.h
 * @brief Declares timing and playback for a component animation.
 */

#ifndef NXR_UI_VIEW_ANIMATION_OPTIONS_H
#define NXR_UI_VIEW_ANIMATION_OPTIONS_H

#include "easing.h"

#include <chrono>
#include <cstdint>

namespace XOS::UI {

/**
 * @brief Describes an animation driven by the hosted window's native display clock.
 */
struct AnimationOptions {
    /**
     * @brief Length of one traversal, greater than zero and at most 24 hours.
     */
    std::chrono::milliseconds duration_{200};

    /**
     * @brief Time to wait before the first traversal, from zero through 24 hours.
     */
    std::chrono::milliseconds delay_{};

    /**
     * @brief Easing curve applied along each traversal.
     */
    Easing easing_ = Easing::Ease();

    /**
     * @brief Total traversals, or zero to repeat while the native clock is available.
     */
    std::uint32_t iterations_ = 1;

    /**
     * @brief True to begin at the destination and initially play toward the origin.
     */
    bool reversed_ = false;

    /**
     * @brief True to reverse the direction at each successive traversal.
     */
    bool alternate_ = false;

    /**
     * @brief False to stage playback until the caller explicitly starts the track.
     */
    bool autoplay_ = true;
};

}

#endif
