/**
 * @file v.h
 * @brief Compose aligned rows, fixed overlays and short UI transitions.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_LAYOUT_V_H
#define APP_SR3D_COMPONENTS_MODULE_LAYOUT_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Center one horizontal run of controls.
 * @param gap Space between adjacent items in logical points.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Row(float gap = 8);

/**
 * @brief Consume the remaining flexible extent.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Space();

/**
 * @brief Declare a fixed overlay inside its local parent.
 * @param x Left offset in points.
 * @param y Top offset in points.
 * @param width Available width in logical points.
 * @param height Available height in logical points.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node At(float x, float y, float width, float height);

/**
 * @brief Fade incoming content without shifting its hit target.
 * @param content Child declaration transferred into this container.
 * @param enabled Whether the control accepts input.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Fade(Node&& content, bool enabled);

/**
 * @brief Separate adjacent rows with a single logical pixel.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Divider();

/** @brief Center a short one-point separator on a toolbar's cross axis. */
[[nodiscard]] Node HeaderDivider();

}

#endif
