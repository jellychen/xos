/**
 * @file v.h
 * @brief Expose native window frame actions.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_WINDOW_BUTTONS_V_H
#define APP_SR3D_COMPONENTS_MODULE_WINDOW_BUTTONS_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Expose native window frame actions.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node WindowButtons(const Dispatch& send);

}

#endif
