/**
 * @file v.h
 * @brief Declare the responsive row of packaged environment maps.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_IBL_PRESETS_V_H
#define APP_SR3D_COMPONENTS_MODULE_IBL_PRESETS_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Select a built-in environment with a single action.
 * @param state Current document state.
 * @param send Window event dispatcher.
 * @return One native button per bundled image.
 */
[[nodiscard]] Node IblPresets(const State& state, const Dispatch& send);

}
#endif
