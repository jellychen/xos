/**
 * @file to-mesh.h
 * @brief Bridge validated Turbo Shape soup to the editable document.
 */
#ifndef APP_SR3D_MODEL_SURFACE_TO_MESH_H
#define APP_SR3D_MODEL_SURFACE_TO_MESH_H

#include "model.h"
#include <stop_token>

namespace XOS::Sr3d::Detail {

/**
 * @brief Convert all bodies in local coordinates without discarding independent sheets or curves.
 * @param source Exact immutable model.
 * @param stop Document cancellation request.
 * @return A complete validated mesh, or null when conversion is unsafe.
 */
[[nodiscard]] SurfaceVersion EditableSolid(const SurfaceModel& source, std::stop_token stop = {});

}
#endif
