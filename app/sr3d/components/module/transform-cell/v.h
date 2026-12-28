/**
 * @file v.h
 * @brief Compose an axis-aligned property row from three related values.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_TRANSFORM_CELL_V_H
#define APP_SR3D_COMPONENTS_MODULE_TRANSFORM_CELL_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/** @brief Keep the numeric tracks, axis headers and trailing actions on the same grid. */
inline constexpr float kTransformGap     = 4;
inline constexpr float kTransformCaption = 74;
inline constexpr float kTransformAction  = 22;

/**
 * @brief Compose an axis-aligned property row from three related values.
 * @param key Catalog key or literal text.
 * @param icon Monochrome property symbol.
 * @param id Stable prefix for the three live value slots.
 * @param reset Trailing reset control or the proportional size toggle.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node TransformCell(Key key, Key icon, Key id, Node reset);

}

#endif
