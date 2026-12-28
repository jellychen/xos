/**
 * @file assembly-edge.h
 * @brief Preserves linear edge direction and construction lineage.
 * @details C++20 adaptation of SolidCraft and SolidCore. See solid/NOTICE.
 */

#ifndef TS_SOLID_HELD_ASSEMBLY_EDGE_H
#define TS_SOLID_HELD_ASSEMBLY_EDGE_H

#include <cstdint>
#include <optional>
#include <vector>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Straight edge over [0, 1] with independent indices in the editable assembly.
 */
struct AssemblyEdge {
    /**
     * @brief Endpoints in increasing parameter order.
     */
    glm::uvec2 vertices_;

    /**
     * @brief Exact source edge if kept, otherwise source edges used by this new piece.
     */
    std::optional<std::uint32_t> source_{};
    std::vector<std::uint32_t>   pieces_{};
};

}

#endif
