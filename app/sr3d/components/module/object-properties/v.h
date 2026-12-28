/**
 * @file v.h
 * @brief Group inspection and transform modules.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_OBJECT_PROPERTIES_V_H
#define APP_SR3D_COMPONENTS_MODULE_OBJECT_PROPERTIES_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Group inspection and transform modules.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node ObjectProperties(const State& state, const Dispatch& send);

}

#endif
