/**
 * @file subdivision-uv.h
 * @brief Installs optional UV layers for all polygon subdivision operators.
 */

#ifndef TS_SURFACE_ALGORITHMS_SUBDIVISION_UV_H
#define TS_SURFACE_ALGORITHMS_SUBDIVISION_UV_H

#include "base/math/subdivision-uv.h"
#include "surface/mesh.h"

#include <string_view>

namespace XOS::TS::Surface {

/**
 * @brief Installs packed UV values without changing vertex positions or connectivity.
 * @param mesh Manifold control mesh. Reacquire property handles after writing.
 * @param uv Optional vertex and corner samples. Corners follow Faces then Halfedges(face)
 * and correspond to ToVertex. Empty ranges leave the corresponding domain unchanged.
 * @param layer Optional layer name. Empty selects v:topo:uv and h:topo:uv. Other names
 * use v:uv:<name> and h:uv:<name> with glm::vec2 storage.
 * @return False without changes for invalid topology, counts, values or property types.
 */
[[nodiscard]] bool
SetSubdivisionUV(Mesh& mesh, const SubdivisionUV& uv, std::string_view layer = {});

}

#endif
