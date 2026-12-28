/**
 * @file v.h
 * @brief Route license, about and edition windows.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_APPLICATION_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_APPLICATION_MENU_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Route license, about and edition windows.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node ApplicationMenu(const State& state, const Dispatch& send);

}

#endif
