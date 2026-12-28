/**
 * @file v.h
 * @brief Show independent PBR presets and channels for the selected object.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_MATERIAL_SETTINGS_V_H
#define APP_SR3D_COMPONENTS_MODULE_MATERIAL_SETTINGS_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Show independent PBR presets and channels for the selected object.
 * @param state Document with one editable surface in the material inspector.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node MaterialSettings(const State& state, const Dispatch& send);

}

#endif
