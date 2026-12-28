/**
 * @file v.h
 * @brief Supply object mode regions independently of window geometry.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_OBJECT_SLOTS_V_H
#define APP_SR3D_COMPONENTS_MODULE_OBJECT_SLOTS_V_H

#include "../base/base.h"
#include "../base/state.h"
#include "../base/slots.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the object mode contributions to their named slots.
 * @param slots Named regions receiving controls for the active mode.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 */
void MountObject(Slots& slots, const State& state, const Dispatch& send);

}

#endif
