/**
 * @file v.h
 * @brief Provide object insertion and selection controls.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_OBJECT_HEADER_V_H
#define APP_SR3D_COMPONENTS_MODULE_OBJECT_HEADER_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Provide object insertion and selection controls.
 * @param state Current object selection and movement preferences.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node ObjectHeader(const State& state, const Dispatch& send);

}

#endif
