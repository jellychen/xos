/**
 * @file v.h
 * @brief Expose native window frame actions.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_WINDOW_BUTTONS_V_H
#define APP_SR3D_COMPONENTS_MODULE_WINDOW_BUTTONS_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Reserve the top right of the document strip for the window actions.
 * @param width Available window width.
 * @return Absolute slot anchored to the right edge.
 */
[[nodiscard]] Node WindowButtonSlot(float width);

/**
 * @brief Keep application command dispatch and the shared desktop caption artwork.
 * @param root Newly built tab row.
 * @param window Owner supplying window policy and zoom state.
 * @param send Desktop event sink.
 */
void AttachWindowButtons(UI::ElementGroup& root, const UI::Window& window, const Dispatch& send);

}

#endif
