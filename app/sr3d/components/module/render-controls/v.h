/**
 * @file v.h
 * @brief Shared switch and segmented control treatment for the render inspector.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_RENDER_CONTROLS_V_H
#define APP_SR3D_COMPONENTS_MODULE_RENDER_CONTROLS_V_H

#include "../base/state.h"
#include "../button/v.h"

namespace XOS::Sr3d::Detail {

/** @brief Build an equal-width option with a compact icon and natural-width caption. */
[[nodiscard]] Node RenderChoice(Key label, Key icon, const Click& action, bool selected);

/** @brief Give each independently adjustable render setting a stable switch. */
[[nodiscard]] Node RenderToggle(Key key, bool flag, const Click& action, Key icon);

}
#endif
