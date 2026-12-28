/**
 * @file v.h
 * @brief Provide collection count and filter tools.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCENE_HEADER_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCENE_HEADER_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Provide collection count and filter tools.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node SceneHeader(const State& state, const Dispatch& send);

}

#endif
