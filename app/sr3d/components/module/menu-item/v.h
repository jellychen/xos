/**
 * @file v.h
 * @brief Size an actionable row from its translated label and selection mark.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_MENU_ITEM_V_H
#define APP_SR3D_COMPONENTS_MODULE_MENU_ITEM_V_H

#include "../base/base.h"

#include <optional>

namespace XOS::Sr3d::Detail {

/**
 * @brief Size an actionable row from its translated label and selection mark.
 * @param title Display caption.
 * @param icon Packaged vector glyph.
 * @param action Menu command.
 * @param selected Check state, or no value for commands without a check column.
 * @param iconSize Square icon slot in logical points. SVG aspect ratios are preserved.
 * @param enabled Unavailable actions retain their layout and are excluded from navigation.
 * @return Detached layout declaration.
 */
[[nodiscard]] Node MenuItem(
    Key                 title,
    Key                 icon,
    const Click&        action,
    std::optional<bool> selected,
    float               iconSize = 16,
    bool                enabled  = true);

}

#endif
