/**
 * @file v.h
 * @brief Provide a draggable title and native close action.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_WINDOW_HEADER_V_H
#define APP_SR3D_COMPONENTS_MODULE_WINDOW_HEADER_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Provide a draggable title and native close action.
 * @param title Localized heading key.
 * @param icon Packaged SVG stem.
 * @param action Callback owned by the control.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node WindowHeader(Key title, Key icon, const Click& action);

}

#endif
