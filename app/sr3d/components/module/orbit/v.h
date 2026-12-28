/**
 * @file v.h
 * @brief Declare the canvas camera trigger and its transient orbit pad.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ORBIT_V_H
#define APP_SR3D_COMPONENTS_MODULE_ORBIT_V_H

#include "m.h"
#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Center the precision panel above the bottom navigation row.
 * @param barWidth Width of the navigation slot in logical points.
 * @return A detached popup anchor that does not affect button layout.
 */
[[nodiscard]] Node OrbitAnchor(float barWidth);

/**
 * @brief Open the panel without replacing the scene or its owner.
 * @param root Workspace containing the trigger.
 * @param orbit Current document's camera controls.
 * @param animate Respect the window's motion preference.
 */
void ShowOrbit(UI::ElementGroup& root, const std::shared_ptr<Orbit>& orbit, bool animate);

}

#endif
