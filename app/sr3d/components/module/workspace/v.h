/**
 * @file v.h
 * @brief Mount named contributions without depending on mode-specific widgets.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_WORKSPACE_V_H
#define APP_SR3D_COMPONENTS_MODULE_WORKSPACE_V_H

#include "../base/base.h"
#include "../workspace-divider/v.h"
#include "../base/slots.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Choose a slot provider for the active mode.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return Detached contributions for the active workbench.
 */
[[nodiscard]] Slots ComposeSlots(const State& state, const Dispatch& send, float width);

/**
 * @brief Mount controls on the desktop grid above the retained scene.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @param size Full logical client size.
 * @param panes Resolved canvas and inspector rectangles.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node
Workspace(const State& state, const Dispatch& send, SkSize size, const WorkspaceBounds& panes);

}

#endif
