/**
 * @file edge-use.h
 * @brief Describes a single directed use of a spatial edge on a trimmed face.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_TOPO_EDGE_USE_H
#define TS_SOLID_TOPO_EDGE_USE_H

#include <cstdint>
#include <glm/vec2.hpp>

namespace XOS::TS::Solid {

/**
 * @brief Links one directed segment to its dense vertex, edge and loop records.
 * @details The segment ends at the start of its successor. UV coordinates follow the face support.
 */
struct EdgeUse {
    /**
     * @brief Start vertex, shared edge, parent loop, next use and opposite use on the other face.
     */
    std::uint32_t vertex_, edge_, loop_, next_, twin_;

    /**
     * @brief Native parameter coordinates at the start of this use.
     */
    glm::dvec2 uv_;
};

}

#endif
