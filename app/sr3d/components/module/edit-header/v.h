/**
 * @file v.h
 * @brief Switch topology selection and choose whole-model operations.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_EDIT_HEADER_V_H
#define APP_SR3D_COMPONENTS_MODULE_EDIT_HEADER_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Switch topology selection and choose whole-model operations.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node EditHeader(const State& state, const Dispatch& send);

/** @brief Mount only commands that do not fit the current toolbar. */
[[nodiscard]] Node EditMoreMenu(const State& state, const Dispatch& send, float height);

}

#endif
