/**
 * @file v.h
 * @brief Supply render mode regions independently of window geometry.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_RENDER_SLOTS_V_H
#define APP_SR3D_COMPONENTS_MODULE_RENDER_SLOTS_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "../base/slots.h"
#include "app/sr3d/event/trace-output.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the render mode contributions to their named slots.
 * @param slots Named regions receiving controls for the active mode.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 */
void MountRender(Slots& slots, const State& state, const Dispatch& send, float width);

/** @brief Adapt the existing action in place so completion never disrupts a parameter drag. */
void ShowTraceAction(UI::ElementGroup& root, TraceStage stage);

}

#endif
