/**
 * @file v.h
 * @brief Return to object mode without changing the document.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_REPAIR_HEADER_V_H
#define APP_SR3D_COMPONENTS_MODULE_REPAIR_HEADER_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Return to object mode without changing the document.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node RepairHeader(const State& state, const Dispatch& send);

}

#endif
