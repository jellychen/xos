/**
 * @file v.h
 * @brief Edit the focused source while retaining the environment controls.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_LIGHT_SETTINGS_V_H
#define APP_SR3D_COMPONENTS_MODULE_LIGHT_SETTINGS_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Edit the focused source while retaining the environment controls.
 * @param state Window snapshot.
 * @param send Window event publisher.
 * @return Detached control declaration.
 */
[[nodiscard]] Node LightSettings(const State& state, const Dispatch& send);

}
#endif
