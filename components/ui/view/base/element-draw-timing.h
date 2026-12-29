/**
 * @file element-draw-timing.h
 * @brief Describes opt-in timing within an element host's completed draw.
 */

#ifndef NXR_UI_VIEW_BASE_ELEMENT_DRAW_TIMING_H
#define NXR_UI_VIEW_BASE_ELEMENT_DRAW_TIMING_H

#include <chrono>
#include <cstddef>
#include <optional>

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

    /**
     * @brief Count of tiles intersecting the visible area.
     */
    std::size_t visible_tiles_ = 0;

    /**
     * @brief Count of cached tiles reused without repainting.
     */
    std::size_t reused_tiles_ = 0;

    /**
     * @brief Count of tile backings recycled in the sampled frame.
     */
    std::size_t recycled_tiles_ = 0;

    /**
     * @brief Sum for caches drawn this frame, including their offscreen backings.
     */
    std::size_t tile_backing_bytes_ = 0;

    /**
     * @brief GPU storage occupied by retained drawing tiles in bytes.
     */
    std::optional<std::size_t> gpu_cache_bytes_;
};

namespace Detail {
/*
 * Scoped per host draw. Nested windows restore the outer observer.
 */
inline thread_local ElementDrawTiming* draw_observer = nullptr;

/**
 * @brief Restores the previous timing observer when the drawing scope exits.
 */
class DrawObserverScope {
public:

    /**
     * @brief State retained to restore or compare the preceding update.
     */
    ElementDrawTiming* previous_ = draw_observer;

    /**
     * @brief Initialize the draw observer scope with the supplied timing.
     * @param timing Timing applied when the target state changes.
     */
    explicit DrawObserverScope(ElementDrawTiming* timing) {
        draw_observer = timing;
    }

    /**
     * @brief Release the resources retained by the draw observer scope instance.
     */
    ~DrawObserverScope() {
        draw_observer = previous_;
    }
};
}

}

#endif
