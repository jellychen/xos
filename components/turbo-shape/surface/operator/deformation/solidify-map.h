/**
 * @file solidify-map.h
 * @brief Element correspondence for a two-sided shell.
 */

#ifndef TS_SURFACE_OPERATOR_DEFORMATION_SOLIDIFY_MAP_H
#define TS_SURFACE_OPERATOR_DEFORMATION_SOLIDIFY_MAP_H

#include "surface/mesh.h"

#include <utility>
#include <vector>

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief The front keeps its original handles. Deleted source slots have invalid partners.
 */
struct SolidifyMap {
    /**
     * @brief Back vertex and face indexed by the original control slot.
     */
    std::vector<Vertex> back_vertices_;
    std::vector<Face>   back_faces_;

    /**
     * @brief Each former free side and its new quad, in boundary traversal order.
     */
    std::vector<std::pair<Halfedge, Face>> walls_;
};

}

#endif
