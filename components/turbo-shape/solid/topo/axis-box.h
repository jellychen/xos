/**
 * @file axis-box.h
 * @brief Identifies a complete axis-aligned rectangular shell.
 */

#ifndef TS_SOLID_TOPO_AXIS_BOX_H
#define TS_SOLID_TOPO_AXIS_BOX_H

#include "boundary.h"
#include <utility>

namespace XOS::TS::Solid::Detail {

/**
 * @brief Recognizes all eight distinct corners and twelve axial edges of a block.
 * @param shell A previously checked immutable boundary.
 * @param bounds Tight vertex bounds.
 * @return True if each planar face is a complete coordinate rectangle.
 */
[[nodiscard]] inline bool IsAxisBox(
    const Boundary&                          shell,
    const std::pair<glm::dvec3, glm::dvec3>& bounds) noexcept {
    if (shell.geometry_ || shell.seams_ || shell.vertices_.size() != 8 ||
        shell.edges_.size() != 12 || shell.faces_.size() != 6 || shell.loops_.size() != 6) {
        return false;
    }
    unsigned seen = 0;
    for (const auto& vertex : shell.vertices_) {
        unsigned corner = 0;
        for (int i = 0; i < 3; ++i) {
            if (vertex[i] == bounds.second[i]) {
                corner |= 1u << i;
            } else if (vertex[i] != bounds.first[i]) {
                return false;
            }
        }
        seen |= 1u << corner;
    }
    if (seen != 255u) {
        return false;
    }
    for (const auto& loop : shell.loops_) {
        if (loop.size_ != 4) {
            return false;
        }
    }
    for (const auto edge : shell.edges_) {
        const auto& p = shell.vertices_[shell.uses_[edge.x].vertex_];
        const auto& q = shell.vertices_[shell.uses_[edge.y].vertex_];
        if ((p.x != q.x) + (p.y != q.y) + (p.z != q.z) != 1) {
            return false;
        }
    }
    return true;
}

}

#endif
