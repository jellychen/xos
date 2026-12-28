/**
 * @file v.h
 * @brief Show import feedback and the measured polygon counts in the viewport.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_MESH_READOUT_V_H
#define APP_SR3D_COMPONENTS_MODULE_MESH_READOUT_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Describe the visible document while reserving space for the orbit controls.
 * @param state Window-local import status.
 * @return A right-aligned single line.
 */
[[nodiscard]] Node MeshReadout(const State& state);

/** @brief Update the viewport statistics without replacing the focused inspector. */
[[nodiscard]] std::string VisibleCounts(const State& state);

}

#endif
