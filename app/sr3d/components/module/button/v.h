/**
 * @file v.h
 * @brief Create accessible actions using the native button state machine.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BUTTON_V_H
#define APP_SR3D_COMPONENTS_MODULE_BUTTON_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Capture the command by value so the layout can outlive its builder.
 * @param send Event sink copied into the declaration.
 * @param command Intent delivered to the owner.
 * @param value Current display value.
 * @return A callable retained by the button.
 */
[[nodiscard]] Click Bind(const Dispatch& send, Command command, int value = 0);

/**
 * @brief Present a flat rounded action with SVG artwork.
 * @param key Catalog key or literal text.
 * @param action Callback owned by the control.
 * @param icon Packaged SVG stem.
 * @param color Normal fill for this control.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Button(Key key, const Click& action, Key icon, Key color = "transparent");

/** @brief An invisible event surface over a composed icon and label. */
[[nodiscard]] Node HitSurface(const Click& action);

/** @brief Draw one of the three axis symbols without font-dependent alignment. */
[[nodiscard]] Node AxisButton(int axis, const Click& action, Key color);

/**
 * @brief Render a numeric segment with the same UI font and baseline as property fields.
 * @param value Live subdivision level.
 * @param action Callback owned by the button.
 * @param active Whether the displayed mesh uses this level.
 * @return One compact, keyboard-focusable text segment.
 */
[[nodiscard]] Node LevelButton(int value, const Click& action, bool active);

/** @brief Select a level, group or issue with one compact numeric SVG symbol. */
[[nodiscard]] Node NumberButton(int value, const Click& action, Key color);

/**
 * @brief Provide an icon-only control with an accessible action name.
 * @param icon Packaged SVG stem.
 * @param label Accessible caption key.
 * @param action Callback owned by the control.
 * @param active Whether to highlight this item.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Glyph(Key icon, Key label, const Click& action, bool active = false);

/**
 * @brief Emphasize the primary action of a panel.
 * @param key Catalog key or literal text.
 * @param icon Packaged SVG stem.
 * @param action Callback owned by the control.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Primary(Key key, Key icon, const Click& action);

/**
 * @brief Keep rail hit targets stationary while the selected background moves.
 * @param icon SVG resource stem.
 * @param label Accessible name.
 * @param action Window-local action.
 * @param selected Whether the shared blue indicator is beneath this target.
 * @return Transparent action with native hover, press and keyboard focus.
 */
[[nodiscard]] Node RailButton(Key icon, Key label, const Click& action, bool selected);

}

#endif
