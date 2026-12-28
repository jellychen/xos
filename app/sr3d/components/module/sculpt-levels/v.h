/**
 * @file v.h
 * @brief Present editable sculpt levels.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_SCULPT_LEVELS_V_H
#define APP_SR3D_COMPONENTS_MODULE_SCULPT_LEVELS_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Present editable sculpt levels.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node SculptResolution(const State& state, const Dispatch& send);

}

#endif
