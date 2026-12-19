/**
 * @file offset-region.h
 * @brief Constructs one shared rim per boundary loop of a selected face region.
 */

#ifndef TS_SURFACE_OPERATOR_FACE_OFFSET_REGION_H
#define TS_SURFACE_OPERATOR_FACE_OFFSET_REGION_H

#include "surface/mesh-connected-faces-cluster.h"

#include <vector>

namespace XOS::TS::Surface::FaceOps::Detail {

/**
 * @brief A selected sector around one perimeter vertex, delimited by two rim sides.
 */
struct OffsetCorner {
    /**
     * @brief Incoming selected side, old vertex and cyclic successor in this loop.
     */
    Halfedge incoming_;
    Vertex   source_;
    size_t   next_ = 0;

    /**
     * @brief Duplicated cap vertex, outer-to-inner spoke and replacement incoming side.
     */
    Vertex   moved_;
    Halfedge up_, cap_;

    /**
     * @brief Inward offset per unit inset thickness, zero for extrusion.
     */
    glm::vec3 direction_{0.0f};
};

/**
 * @brief Connects all outer and hole boundaries, preserving the selected face handles.
 * @param mesh Live manifold receiving walls at their initial coordinates.
 * @param cluster Edge-connected selection, with each boundary represented.
 * @param inset Compute even boundary offsets before linking the walls.
 * @return One entry per boundary side, empty when the selection has no perimeter.
 */
[[nodiscard]] std::vector<OffsetCorner>
ConnectRegion(Mesh& mesh, const MeshConnectedFacesCluster& cluster, bool inset);

}

#endif
