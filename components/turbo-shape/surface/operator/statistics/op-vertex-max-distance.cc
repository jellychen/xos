/**
 * @file op-vertex-max-distance.cc
 * @brief Op vertex max distance for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::StatisticsOps {

/**
 * @brief Applies the vertex max distance operation to the current selection.
 * @param queryPoint Query point.
 * @param distance Distance in model units.
 * @return Vertex max distance.
 */
Vertex OP::VertexMaxDistance(const glm::vec3& queryPoint, float* distance) const {
    /*
     * Assert that the mesh is valid.
     */
    assert(mesh_);
    Vertex vertex;

    float maxDistance = std::numeric_limits<float>::min();

    for (auto v : mesh_->Vertices()) {
        const auto& point = mesh_->GetPosition(v);

        glm::vec3 p = {point[0], point[1], point[2]};

        auto d = glm::distance(p, queryPoint);

        /*
         * Set the vertex to the current vertex and set the maximum distance to the current
         * distance.
         */
        if (d > maxDistance) {
            vertex      = v;
            maxDistance = d;
        }
    }

    if (distance) {
        *distance = maxDistance;
    }

    return vertex;
}

}
