/**
 * @file v.h
 * @brief Adjust image-based illumination and ambient intensity.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ENVIRONMENT_SETTINGS_V_H
#define APP_SR3D_COMPONENTS_MODULE_ENVIRONMENT_SETTINGS_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Adjust image-based illumination and ambient intensity.
 * @param state Read-only presentation snapshot.
 * @param send Event sink copied into the declaration.
 * @return A detached declaration owned by the caller.
 */
[[nodiscard]] Node EnvironmentSettings(const State& state, const Dispatch& send);

}

#endif
