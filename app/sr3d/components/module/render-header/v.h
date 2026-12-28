/**
 * @file v.h
 * @brief Expose render quality, look development and the camera inspector.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_RENDER_HEADER_V_H
#define APP_SR3D_COMPONENTS_MODULE_RENDER_HEADER_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the camera accessible independently of the selected rendering tier.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @param width Available logical window width.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node RenderHeader(const State& state, const Dispatch& send, float width);

}

#endif
