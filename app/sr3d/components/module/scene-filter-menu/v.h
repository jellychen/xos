/**
 * @file v.h
 * @brief Offer object selection actions or filter the workspace by type.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCENE_FILTER_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCENE_FILTER_MENU_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Offer object selection actions or filter the workspace by type.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node SceneFilterMenu(const State& state, const Dispatch& send);

}

#endif
