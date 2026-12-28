/**
 * @file v.h
 * @brief Open the native light picker from a color well and a hex readout.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_LIGHT_COLOR_V_H
#define APP_SR3D_COMPONENTS_MODULE_LIGHT_COLOR_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Open the native light picker from a color well and a hex readout.
 * @param color Current sRGB selection.
 * @param command Destination color command.
 * @param send Window event publisher.
 * @return Detached control declaration.
 */
[[nodiscard]] Node LightColor(int color, Command command, const Dispatch& send);

}
#endif
