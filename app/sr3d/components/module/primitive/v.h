/**
 * @file v.h
 * @brief Reusable generator controls for a single procedural root.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_PRIMITIVE_V_H
#define APP_SR3D_COMPONENTS_MODULE_PRIMITIVE_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Declare only the parameters supported by this generator.
 * @param item Single selected procedural mesh.
 * @param send Command publisher for explicit conversion.
 * @return Detached inspector card.
 */
[[nodiscard]] Node PrimitivePanel(const SceneObject& item, const Dispatch& send);

/**
 * @brief Connect mounted fields to their per-window gesture channel.
 * @param root Workspace containing the fields.
 * @param state Live document at mount time.
 * @param events Window bus.
 * @return Listener owned by this workspace.
 */
[[nodiscard]] Subscriber::Subscription BindPrimitive(
    UI::ElementGroup&                    root,
    const State&                         state,
    const std::shared_ptr<WindowEvents>& events);

}

#endif
