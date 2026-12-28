/**
 * @file v.h
 * @brief Configure object-mode quad or voxel reconstruction in a single property cell.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_MESH_REMESH_V_H
#define APP_SR3D_COMPONENTS_MODULE_MESH_REMESH_V_H

#include "../base/base.h"
#include "../base/state.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Configure object-mode quad or voxel reconstruction in a single property cell.
 * @param state Immutable active document snapshot.
 * @param send Window-local command publisher.
 * @return Detached inspector content.
 */
[[nodiscard]] Node RemeshCell(const State& state, const Dispatch& send);

}

#endif
