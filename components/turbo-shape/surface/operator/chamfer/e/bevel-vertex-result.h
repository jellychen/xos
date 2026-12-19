/**
 * @file bevel-vertex-result.h
 * @brief Bevel vertex result used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_BEVEL_VERTEX_RESULT_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_BEVEL_VERTEX_RESULT_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {
using VertexListById = std::vector<std::pair<IndexType, std::vector<Vertex>>>;
using VertexById     = std::vector<std::pair<IndexType, Vertex>>;

/**
 * @brief Bevel vertex result for chamfer editing.
 */
struct BevelVertexResult {
    /**
     * @brief Valence.
     */
    size_t valence_ = 0;

    /**
     * @brief Original vertex.
     */
    Vertex original_vertex_;

    /**
     * @brief Stationary endpoint shared with the unselected part of a split edge.
     */
    Vertex stop_;

    /**
     * @brief New vertices in storage order.
     */
    std::vector<Vertex> new_vertices_;

    /**
     * @brief Selected edges in storage order.
     */
    std::vector<Edge> selected_edges_;

    /**
     * @brief Face vertex map.
     */
    VertexListById face_vertex_map_;

    /**
     * @brief Edge vertex map.
     */
    VertexById edge_vertex_map_;
};
}

#endif
