/**
 * @file v.h
 * @brief Identify the two temporary layers on the dashboard.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_REMESH_OVERLAY_V_H
#define APP_SR3D_COMPONENTS_MODULE_REMESH_OVERLAY_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Display source and result counts without intercepting camera gestures.
 * @param state Document with an accepted preview.
 * @param canvas Current dashboard area.
 * @return Full canvas input target with compact labels.
 */
[[nodiscard]] Node RemeshOverlay(const State& state, const SkRect& canvas);

}

#endif
