/**
 * @file v.h
 * @brief Offer bed placement policies without changing the default one-click action.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_PLACEMENT_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_PLACEMENT_MENU_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Offer applicable print bed actions for the current selection.
 * @param state Current window selection.
 * @param send Window-local action publisher.
 * @return Content-sized menu.
 */
[[nodiscard]] Node PlacementMenu(const State& state, const Dispatch& send);

}
#endif
