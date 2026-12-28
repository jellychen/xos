/**
 * @file v.h
 * @brief Display a format or device with a secondary description.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_CHOICE_CELL_V_H
#define APP_SR3D_COMPONENTS_MODULE_CHOICE_CELL_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Display a format or device with a secondary description.
 * @param title Localized heading key.
 * @param subtitle Secondary caption.
 * @param icon Packaged SVG stem.
 * @param active Whether to highlight this item.
 * @param action Callback owned by the control.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node ChoiceCell(Key title, Key subtitle, Key icon, bool active, const Click& action);

}

#endif
