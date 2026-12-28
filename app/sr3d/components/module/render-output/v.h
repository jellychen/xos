/**
 * @file v.h
 * @brief Use the same framing controls for all image exports.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_RENDER_OUTPUT_V_H
#define APP_SR3D_COMPONENTS_MODULE_RENDER_OUTPUT_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Use the same framing controls for all image exports.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node RenderOutput(const State& state, const Dispatch& send);

}

#endif
