/**
 * @file v.h
 * @brief Insert a punctual or rectangular light into the active viewport.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_LIGHT_MENU_V_H
#define APP_SR3D_COMPONENTS_MODULE_LIGHT_MENU_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Insert a punctual or rectangular light into the active viewport.
 * @param state Current document selection and light names.
 * @param send Window event publisher.
 * @return Detached control declaration.
 */
[[nodiscard]] Node LightMenu(const State& state, const Dispatch& send);

}
#endif
