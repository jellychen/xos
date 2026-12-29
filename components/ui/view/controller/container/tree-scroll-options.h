/**
 * @file tree-scroll-options.h
 * @brief Declares positioning and motion for a tree reveal.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_SCROLL_OPTIONS_H
#define NXR_UI_VIEW_CONTROLLER_CONTAINER_TREE_SCROLL_OPTIONS_H

#include <chrono>

namespace XOS::UI {

/**
 * @brief Determines how a target row aligns with the viewport.
 */
enum class TreeScrollAlignment {
    /**
     * @brief Make the smallest movement that reveals the full row.
     */
    NEAREST,

    /**
     * @brief Align the top of the row to the viewport start.
     */
    START,

    /**
     * @brief Center the row in the viewport.
     */
    CENTER,

    /**
     * @brief Align the bottom of the row to the viewport end.
     */
    END,
};

/**
 * @brief Scroll target alignment and optional native-clock animation.
 */
struct TreeScrollOptions {
    /**
     * @brief Desired placement before clamping to the scroll bounds.
     */
    TreeScrollAlignment alignment_ = TreeScrollAlignment::NEAREST;

    /**
     * @brief Animation duration. Zero positions immediately.
     */
    std::chrono::milliseconds duration_{};
};

}

#endif
