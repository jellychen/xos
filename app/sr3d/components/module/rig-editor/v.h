/**
 * @file v.h
 * @brief Isolated rigging panels and an in-viewport key track.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_RIG_EDITOR_V_H
#define APP_SR3D_COMPONENTS_MODULE_RIG_EDITOR_V_H
#include "../base/base.h"
#include "../base/state.h"
#include "../base/slots.h"
#include "app/sr3d/model/rig-view.h"

namespace XOS::Sr3d::Detail {
void               MountRig(Slots& slots, const State& state, const Dispatch& send);
[[nodiscard]] Node RigTimeline(const RigView& view, const Dispatch& send, float width);
void               UpdateRigTimeline(UI::ElementGroup& root, const RigView& view);
}
#endif
