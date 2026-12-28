/**
 * @file v.h
 * @brief Group brush radius, pressure strength and symmetry controls.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCULPT_HEADER_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCULPT_HEADER_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Group brush radius, pressure strength and symmetry controls.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node SculptHeader(const State& state, const Dispatch& send);

}

#endif
