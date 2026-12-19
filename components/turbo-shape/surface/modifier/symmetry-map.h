/**
 * @file symmetry-map.h
 * @brief Source slots mapped to the reflected half of one accepted symmetry result.
 */

#ifndef TS_SURFACE_MODIFIER_SYMMETRY_MAP_H
#define TS_SURFACE_MODIFIER_SYMMETRY_MAP_H

#include "surface/mesh.h"

#include <vector>

namespace XOS::TS::Surface {

/**
 * @brief Index by original slot. Deleted slots stay invalid. Rebuild after changing topology.
 */
struct SymmetryMap {
    /**
     * @brief Reflected vertex, or the original vertex for a welded sample.
     */
    std::vector<Vertex> vertices_;

    /**
     * @brief Reflected directed edge with endpoints reversed to retain outward winding.
     */
    std::vector<Halfedge> reversed_;

    /**
     * @brief New face for each original polygon, including all its original corners.
     */
    std::vector<Face> faces_;

    /**
     * @brief Maps a face corner by its destination vertex instead of its incoming edge.
     * @param source Original control version.
     * @param side Occupied halfedge of the control mesh.
     * @return Reflected incoming side, invalid for a missing or unoccupied slot.
     */
    [[nodiscard]] Halfedge Corner(const Mesh& source, Halfedge side) const {
        if (!source.Available(side) || source.IsBoundary(side)) {
            return {};
        }
        const auto index = source.NextHalfedge(side).Index();
        return index < reversed_.size() ? reversed_[index] : Halfedge{};
    }
};

}

#endif
