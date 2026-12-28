/**
 * @file v.h
 * @brief Route the material, lighting, camera and trace inspectors.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_RENDER_PROPERTIES_V_H
#define APP_SR3D_COMPONENTS_MODULE_RENDER_PROPERTIES_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Build a continuous list for the current selection or render settings.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node RenderProperties(const State& state, const Dispatch& send);

}

#endif
