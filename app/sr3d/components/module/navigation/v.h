/**
 * @file v.h
 * @brief Present the bottom viewport controls for free-camera workflows.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_NAVIGATION_V_H
#define APP_SR3D_COMPONENTS_MODULE_NAVIGATION_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep camera access in the same slot across editing and preview modes.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node Navigation(const State& state, const Dispatch& send);

}

#endif
