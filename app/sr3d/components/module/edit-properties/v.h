/**
 * @file v.h
 * @brief Replace local tools when the selection domain changes.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_EDIT_PROPERTIES_V_H
#define APP_SR3D_COMPONENTS_MODULE_EDIT_PROPERTIES_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Replace local tools when the selection domain changes.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node EditProperties(const State& state, const Dispatch& send);

}

#endif
