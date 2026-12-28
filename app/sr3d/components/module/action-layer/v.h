/**
 * @file v.h
 * @brief Place a focusable hit target over a composed label without obscuring it.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ACTION_LAYER_V_H
#define APP_SR3D_COMPONENTS_MODULE_ACTION_LAYER_V_H

#include "../base/base.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Place a focusable hit target over a composed label without obscuring it.
 * @param title Accessible caption.
 * @param action Activation callback.
 * @return Detached layout declaration.
 */
[[nodiscard]] Node ActionLayer(Key title, const Click& action);

}

#endif
