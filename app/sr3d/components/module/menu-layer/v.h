/**
 * @file v.h
 * @brief Anchor one modal menu above the rest of the workspace.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_MENU_LAYER_V_H
#define APP_SR3D_COMPONENTS_MODULE_MENU_LAYER_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Route list navigation to the open popup, keeping document shortcuts out of it.
 * @param host Native keyboard and focus owner.
 * @param key Press delivered before platform text-command translation.
 */
void NavigateMenu(UI::ElementHost& host, const UI::KeyEvent& key);

/**
 * @brief Anchor one modal menu above the rest of the workspace.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @param width Available width in logical points.
 * @param height Available height in logical points.
 * @param anchorLeft Measured leading edge of the toolbar menu trigger.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node MenuLayer(
    const State&    state,
    const Dispatch& send,
    float           width,
    float           height,
    float           anchorLeft,
    float           anchorTop = kTitleHeight);

}

#endif
