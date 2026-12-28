/**
 * @file assembly-edge-history.h
 * @brief Distinguishes direct edge descendants from new intersections.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_ASSEMBLY_EDGE_HISTORY_H
#define TS_SOLID_HELD_ASSEMBLY_EDGE_HISTORY_H

#include "assembly-origin.h"

#include <array>
#include <vector>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Provenance of an edge that separates two assembled faces.
 */
struct AssemblyEdgeHistory {
    /**
     * @brief Output face indices in canonical walk order.
     */
    glm::uvec2 faces_;

    /**
     * @brief Sorted source edge numbers, or two distinct sorted face-origin sets.
     * @details Both are empty on an edge splitting one face or a newly generated face.
     */
    std::vector<std::uint32_t>                 pieces_;
    std::array<std::vector<AssemblyOrigin>, 2> meeting_;
};

}

#endif
