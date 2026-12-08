/**
 * @file element-draw-timing.h
 * @brief Describes opt-in timing within an element host's completed draw.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_DRAW_TIMING_H
#define NXR_UI_VIEW_BASE_ELEMENT_DRAW_TIMING_H

#include <chrono>

namespace XOS::UI {

/**
 * @brief UI-thread work measured within one complete draw, excluding surface acquisition and
 * submission.
 */
struct ElementDrawTiming {
    /**
     * @brief Entry into the element host before preparing the logical viewport.
     */
    std::chrono::steady_clock::time_point started_{};

    /**
     * @brief Combined layout before and after advancing the frame, including row realization.
     */
    std::chrono::steady_clock::duration layout_{};

    /**
     * @brief Frame callbacks, animation sampling and scroll inertia.
     */
    std::chrono::steady_clock::duration frame_update_{};

    /**
     * @brief Synchronizing any native children before Skia paint.
     */
    std::chrono::steady_clock::duration native_children_{};

    /**
     * @brief Skia painting of the scene and any in-window popup.
     */
    std::chrono::steady_clock::duration paint_{};

    /**
     * @brief Pointer, input-method and follow-up display scheduling after painting.
     */
    std::chrono::steady_clock::duration finish_{};

    /**
     * @brief Finish time for the host, before handing the completed surface back to the window.
     */
    std::chrono::steady_clock::time_point ended_{};
};

}

#endif
