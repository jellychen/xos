/**
 * @file v.h
 * @brief Control interactive and final GPU sampling, path depth and denoising.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_TRACE_SETTINGS_V_H
#define APP_SR3D_COMPONENTS_MODULE_TRACE_SETTINGS_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Control interactive and final GPU sampling, path depth and denoising.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node TraceSettings(const State& state, const Dispatch& send);

}

#endif
