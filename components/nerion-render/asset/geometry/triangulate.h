/**
 * @file triangulate.h
 * @brief Shared polygon triangulation for CPU mesh import.
 */

#ifndef NXR_RENDER_ASSET_GEOMETRY_TRIANGULATE_H
#define NXR_RENDER_ASSET_GEOMETRY_TRIANGULATE_H

#include "../../scene/vertex.h"

#include <cstdint>
#include <vector>

namespace XOS::Nerion::Detail {

/**
 * @brief Append ear-clipped triangles, consuming the face indices and preserving winding.
 * @param face Polygon indices in their authored winding order.
 * @param vertices Geometry referenced by the polygon indices.
 * @param indices Destination triangle index list.
 * @param useFbxOrder Visit ears in the Three.js FBX loader's order for deformed polygons.
 */
void Triangulate(
    std::vector<std::uint32_t>& face,
    const std::vector<Vertex>&  vertices,
    std::vector<std::uint32_t>& indices,
    bool                        useFbxOrder = false);

}  // namespace XOS::Nerion::Detail
#endif
