/**
 * @file v.h
 * @brief Coordinate mode transitions on the native display clock.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_MOTION_V_H
#define APP_SR3D_COMPONENTS_MODULE_MOTION_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Animate only incoming, already mounted workspace slots.
 * @param root Surface containing the current mode.
 * @param state Incoming workflow snapshot.
 * @param before Previous workflow snapshot.
 */
void PlayMotion(UI::ElementGroup& root, const State& state, const State& before);

}

#endif
