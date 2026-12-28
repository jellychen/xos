/**
 * @file v.h
 * @brief Entry actions for a document without meshes.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCENE_START_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCENE_START_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/** @brief Add a model through the same document commands as the main toolbar. */
[[nodiscard]] Node SceneStart(const State& state, const Dispatch& send);

}

#endif
