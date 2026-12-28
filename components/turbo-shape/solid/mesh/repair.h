/**
 * @file repair.h
 * @brief Stores a detached mesh with diagnostic counts.
 * @details C++20 adaptation of SolidCore meshfit and faceted exchange. See solid/NOTICE.
 */

#ifndef TS_SOLID_MESH_REPAIR_H
#define TS_SOLID_MESH_REPAIR_H

#include "repair-report.h"

#include <vector>
#include <glm/vec3.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Detached intermediate triangles for diagnosis, including unfilled boundaries.
 * @details Pass both buffers to ReconstructMesh before using the result as a solid.
 */
struct MeshRepair {
    /**
     * @brief Source-space coordinates in mm, indexed triangles and their diagnostic counts.
     */
    std::vector<glm::dvec3> positions_;
    std::vector<glm::uvec3> triangles_;
    MeshRepairReport        report_;
};

}

#endif
