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

    std::size_t visible_tiles_ = 0;
    std::size_t reused_tiles_ = 0;
    std::size_t recycled_tiles_ = 0;
    /** Sum for caches drawn this frame, including their offscreen backings. */
    std::size_t tile_backing_bytes_ = 0;
    std::optional<std::size_t> gpu_cache_bytes_;
};

namespace Detail {
// Scoped per host draw. Nested windows restore the outer observer.
inline thread_local ElementDrawTiming* draw_observer = nullptr;
struct DrawObserverScope {
    ElementDrawTiming* previous_ = draw_observer;
    explicit DrawObserverScope(ElementDrawTiming* timing) { draw_observer = timing; }
    ~DrawObserverScope() { draw_observer = previous_; }
};
}

}

#endif
