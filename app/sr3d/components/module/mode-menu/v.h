/**
 * @file v.h
 * @brief Switch between the four workspaces.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_MODE_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_MODE_MENU_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Switch between the four workspaces.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node ModeMenu(const State& state, const Dispatch& send);

}

#endif
