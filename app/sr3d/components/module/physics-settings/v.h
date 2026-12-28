/** @file v.h
 *  @brief Rigid-body settings for a single mesh or generator.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_PHYSICS_SETTINGS_V_H
#define APP_SR3D_COMPONENTS_MODULE_PHYSICS_SETTINGS_V_H
#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/timeline.h"

namespace XOS::Sr3d::Detail {
/** @brief Mount shared object and scene controls in either viewport inspector. */
void AppendPhysicsSettings(Node& panels, const State& state, const Dispatch& send);
Node DropChartView(bool animate);
std::function<void(int)>              BindBakeProgress(UI::ElementGroup& root);
std::function<void(const DropTrace&)> BindDropChart(UI::ElementGroup& root);
/** @brief Update only the mounted transport buttons, never rebuild the panel on a frame tick. */
std::function<void(PreviewStatus)> BindPhysicsControls(UI::ElementGroup& root, const State& state);
}
#endif
