/**
 * @file v.h
 * @brief Expose mutually exclusive selection, navigation and transform tools.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_TOOL_RAIL_V_H
#define APP_SR3D_COMPONENTS_MODULE_TOOL_RAIL_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Expose mutually exclusive selection, navigation and transform tools.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node ToolRail(const State& state, const Dispatch& send);

}

#endif
