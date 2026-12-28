/**
 * @file v.h
 * @brief Combine brush, mask and reconstruction groups.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCULPT_PROPERTIES_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCULPT_PROPERTIES_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Combine brush, mask and reconstruction groups.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node SculptProperties(const State& state, const Dispatch& send);

}

#endif
