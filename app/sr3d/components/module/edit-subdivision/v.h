/**
 * @file v.h
 * @brief Present the live subdivision modifier.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_EDIT_SUBDIVISION_V_H
#define APP_SR3D_COMPONENTS_MODULE_EDIT_SUBDIVISION_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Present the live subdivision modifier.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node EditSubdivision(const State& state, const Dispatch& send);

}

#endif
