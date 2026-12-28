/**
 * @file v.h
 * @brief Supply sculpt mode regions independently of window geometry.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCULPT_SLOTS_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCULPT_SLOTS_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "../base/slots.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the sculpt mode contributions to their named slots.
 * @param slots Named regions receiving controls for the active mode.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 */
void MountSculpt(Slots& slots, const State& state, const Dispatch& send);

}

#endif
