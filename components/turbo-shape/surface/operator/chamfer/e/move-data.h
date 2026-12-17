/**
 * @file move-data.h
 * @brief Move data used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_MOVE_DATA_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_MOVE_DATA_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Move data for chamfer editing.
 */
struct MoveData {
    /**
     * @brief Original vertex.
     */
    Vertex original_vertex_;

    /**
     * @brief Vertex associated with this record.
     */
    Vertex vertex_;

    /**
     * @brief Base position.
     */
    glm::vec3 base_position_{0, 0, 0};

    /**
     * @brief Direction in model space.
     */
    glm::vec3 direction_{0, 0, 0};

    /**
     * @brief Scale factor.
     */
    float scale_factor_ = 1.0f;

    /**
     * @brief Constraint edge order in storage order.
     */
    std::vector<Edge> constraint_edge_order_;

    /**
     * @brief Neighbor vertices in storage order.
     */
    std::vector<Vertex> neighbor_vertices_;

    /**
     * @brief Edge directions in storage order.
     */
    std::vector<glm::vec3> edge_directions_;

    /**
     * @brief Valence.
     */
    size_t valence_ = 0;

    /**
     * @brief Efficiencies in storage order.
     */
    std::vector<std::pair<IndexType, float>> efficiencies_;
};
}

#endif
