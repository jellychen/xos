/**
 * @file v.h
 * @brief Describe input hints and units for the active workspace.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_STATUS_BAR_V_H
#define APP_SR3D_COMPONENTS_MODULE_STATUS_BAR_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "app/sr3d/event/window.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Describe input hints and units for the active workspace.
 * @param state Active workspace and primary tool.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node StatusBar(const State& state);

/**
 * @brief Exchange footer hints only when a sculpt dial opens or closes.
 * @param root Mounted workspace containing both hint rows.
 * @param events Window-local brush previews.
 * @return Subscription for this workspace generation.
 */
[[nodiscard]] Subscriber::Subscription BindBrushHints(
    UI::ElementGroup&                    root,
    const std::shared_ptr<WindowEvents>& events);

}

#endif
