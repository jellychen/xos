/**
 * @file window-anchor.h
 * @brief Place a window against an anchor within the available work area.
 */

#ifndef XOS_UI_BACKEND_WINDOW_ANCHOR_H
#define XOS_UI_BACKEND_WINDOW_ANCHOR_H

#include "include/core/SkRect.h"
#include <algorithm>

namespace XOS::UI {

/**
 * @brief Row-major positions relative to the usable monitor area, in desktop coordinates.
 */
enum class WindowAnchor {
    /**
     * @brief Top left window anchor for the window anchor.
     */
    TOP_LEFT,

    /**
     * @brief Top window anchor for the window anchor.
     */
    TOP,

    /**
     * @brief Top right window anchor for the window anchor.
     */
    TOP_RIGHT,

    /**
     * @brief Left window anchor for the window anchor.
     */
    LEFT,

    /**
     * @brief Center window anchor for the window anchor.
     */
    CENTER,

    /**
     * @brief Right window anchor for the window anchor.
     */
    RIGHT,

    /**
     * @brief Bottom left window anchor for the window anchor.
     */
    BOTTOM_LEFT,

    /**
     * @brief Bottom window anchor for the window anchor.
     */
    BOTTOM,

    /**
     * @brief Bottom right window anchor for the window anchor.
     */
    BOTTOM_RIGHT
};

namespace Detail {
/**
 * @brief Position the window against a work-area anchor while retaining visibility.
 * @param anchor Reference point or element for positioning.
 * @param work Work.
 * @param width Horizontal extent in the target coordinate space.
 * @param height Vertical extent in the target coordinate space.
 * @return Bounds of the anchor frame in the active coordinate space.
 */
inline SkIRect AnchorFrame(WindowAnchor anchor, SkIRect work, int width, int height) {
    const auto index = static_cast<unsigned>(anchor);
    if (index > 8 || work.isEmpty() || width <= 0 || height <= 0) {
        return SkIRect::MakeEmpty();
    }
    width             = std::min(width, work.width());
    height            = std::min(height, work.height());
    const auto offset = [](int space, unsigned alignment) {
        return alignment == 0 ? 0 : alignment == 1 ? space / 2 : space;
    };
    return SkIRect::MakeXYWH(
        work.left() + offset(work.width() - width, index % 3),
        work.top() + offset(work.height() - height, index / 3),
        width,
        height);
}
}
}

#endif  // XOS_UI_BACKEND_WINDOW_ANCHOR_H
