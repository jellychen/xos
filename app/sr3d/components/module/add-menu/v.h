/**
 * @file v.h
 * @brief Present primitive choices as a compact dropdown.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ADD_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_ADD_MENU_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Present primitive choices as a compact dropdown.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node AddMenu(const State& state, const Dispatch& send);

}

#endif
