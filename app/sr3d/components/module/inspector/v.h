/**
 * @file v.h
 * @brief Separate a fixed scene tree, scroll content and a pinned primary action.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_INSPECTOR_V_H
#define APP_SR3D_COMPONENTS_MODULE_INSPECTOR_V_H

#include "../base/base.h"
#include "../base/slots.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Separate a fixed scene tree, scroll content and a pinned primary action.
 * @param slots Named regions receiving controls for the active mode.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Inspector(Slots& slots);

}

#endif
