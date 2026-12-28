/**
 * @file v.h
 * @brief Keep render method selection visible above the scrollable inspector.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_RENDER_ENGINE_V_H
#define APP_SR3D_COMPONENTS_MODULE_RENDER_ENGINE_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep render method selection visible above the scrollable inspector.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node RenderEngine(const State& state, const Dispatch& send);

}

#endif
