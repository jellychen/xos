/**
 * @file display-mesh.h
 * @brief Retains evaluated display vertices at model precision before GPU packing.
 * @details C++20 adaptation of SolidCore solidcore-tess and cad-mesh. See solid/NOTICE.
 */

#ifndef TS_SOLID_TESSELLATION_DISPLAY_MESH_H
#define TS_SOLID_TESSELLATION_DISPLAY_MESH_H

#include <cstdint>
#include <vector>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief An evaluated plan whose shared edge nodes have identical positions across face boundaries.
 */
struct DisplayMesh {
    /**
     * @brief Positions and outward unit normals in face order.
     */
    std::vector<glm::dvec3> positions_, normals_;

    /**
     * @brief Oriented facets and corresponding boundary face ids.
     */
    std::vector<glm::uvec3>    triangles_;
    std::vector<std::uint32_t> triangle_faces_;
};

}

#endif
