/**
 * @file v.h
 * @brief Use one full-row target for a setting and its switch.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_TOGGLE_CELL_V_H
#define APP_SR3D_COMPONENTS_MODULE_TOGGLE_CELL_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Draw the switch using the committed setting, including its off position.
 * @param flag Current setting.
 * @param thumb Optional identifier for local switch motion.
 * @return A non-interactive indicator for the enclosing control.
 */
[[nodiscard]] Node SwitchMark(bool flag, Key thumb = {});

/** @brief Stable visual track identifiers within a property rail. */
inline constexpr Key kTogglePrefix = "inspector-toggle-";

/**
 * @brief Continue the moving thumb and color together when a row is rebuilt.
 * @param previous Previous visual track in this inspector.
 * @param current Newly installed track, already carrying the logical value.
 */
void TransitionMark(const UI::ElementGroup& previous, UI::ElementGroup& current);

/**
 * @brief Let keyboard and pointer activation use the same command.
 * @param key Localized property name.
 * @param flag Current setting.
 * @param action Command for the whole row.
 * @param icon Optional supporting SVG.
 * @param enabled Whether activation is possible.
 * @param thumb Optional identifier for local switch motion.
 * @return A single accessible button with a right-aligned switch.
 */
[[nodiscard]] Node ToggleCell(
    Key          key,
    bool         flag,
    const Click& action,
    Key          icon    = {},
    bool         enabled = true,
    Key          thumb   = {});

}

#endif
