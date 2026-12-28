/**
 * @file v.h
 * @brief Shared sculpt brush action for the tool rail and recent tools.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_BRUSH_BUTTON_V_H
#define APP_SR3D_COMPONENTS_MODULE_BRUSH_BUTTON_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/** @brief Pair the same cached stamp with a localized name in the library. */
[[nodiscard]] Node NamedBrush(int index, const Click& action, bool selected);

/**
 * @brief Present a non-interactive brush thumbnail using the same source as the tool rail.
 * @param index Stable brush identifier.
 * @param size Side length in logical points.
 * @return A detached preview without a focus or pointer target.
 */
[[nodiscard]] Node BrushStamp(int index, float size);

/**
 * @brief Build a brush action with its original packaged preview.
 * @param index Stable brush ID, independent of toolbar order.
 * @param title Localized label or translation key for the tooltip and accessibility.
 * @param send Document command publisher.
 * @param selected Whether a selection indicator is already beneath the button.
 * @return Detached button with the brush action bound to this window.
 */
[[nodiscard]] Node BrushButton(int index, Key title, const Dispatch& send, bool selected);

}

#endif
