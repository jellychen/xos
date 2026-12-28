/**
 * @file v.h
 * @brief Assemble an owner-modal window from independent header, body and footer declarations.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_WINDOW_FRAME_V_H
#define APP_SR3D_COMPONENTS_MODULE_WINDOW_FRAME_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Assemble an owner-modal window from independent header, body and footer declarations.
 * @param title Localized heading key.
 * @param icon Packaged SVG stem.
 * @param content Child declaration transferred into this container.
 * @param actions Footer buttons in display order.
 * @param close Callback that dismisses the window.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node
WindowFrame(Key title, Key icon, Node&& content, Node&& actions, const Click& close);

}

#endif
