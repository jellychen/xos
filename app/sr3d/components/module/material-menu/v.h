/**
 * @file v.h
 * @brief Declare the selected surface's preset and texture popovers.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_MATERIAL_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_MATERIAL_MENU_V_H
#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {
/** @brief Size the popup to the active family or channel. */
[[nodiscard]] Node MaterialMenu(const State& state, const Dispatch& send);
}
#endif
