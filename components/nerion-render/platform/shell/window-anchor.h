/**
 * @file window-anchor.h
 * @brief Named placements within one desktop screen.
 */

#ifndef NXR_RENDER_PLATFORM_SHELL_WINDOW_ANCHOR_H
#define NXR_RENDER_PLATFORM_SHELL_WINDOW_ANCHOR_H

namespace XOS::Nerion {

/**
 * @brief Align the corresponding point of the entire window with the point on its output.
 */
enum class WindowAnchor {
    /**
     * @brief Align the upper left corners.
     */
    TOP_LEFT,

    /**
     * @brief Center horizontally along the upper edge.
     */
    TOP,

    /**
     * @brief Align the upper right corners.
     */
    TOP_RIGHT,

    /**
     * @brief Center vertically along the left edge.
     */
    LEFT,

    /**
     * @brief Center along both axes.
     */
    CENTER,

    /**
     * @brief Center vertically along the right edge.
     */
    RIGHT,

    /**
     * @brief Align the lower left corners.
     */
    BOTTOM_LEFT,

    /**
     * @brief Center horizontally along the lower edge.
     */
    BOTTOM,

    /**
     * @brief Align the lower right corners.
     */
    BOTTOM_RIGHT,
};

}

#endif
