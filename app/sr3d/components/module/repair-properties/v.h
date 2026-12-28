/**
 * @file v.h
 * @brief Show settings for the current repair step.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_REPAIR_PROPERTIES_V_H
#define APP_SR3D_COMPONENTS_MODULE_REPAIR_PROPERTIES_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Show settings for the current repair step.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node RepairProperties(const State& state, const Dispatch& send);

}

#endif
