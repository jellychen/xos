/**
 * @file op-vertex-center.cc
 * @brief Op vertex center for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::StatisticsOps {

/**
 * @brief Retrieves the vertex center of the statistics editing operation.
 * @return Vertex center.
 */
glm::vec3 OP::VertexCenter() const {
    assert(mesh_);

    /*
     * Initialize the center to 0,0,0.
     */
    glm::vec3 center = {0, 0, 0};

    /*
     * Initialize the count to 0.
     */
    int count = 0;

    /*
     * Loop through all the vertices.
     */
    for (auto v : mesh_->Vertices()) {
        /*
         * Get the position of the current vertex.
         */
        const auto& point = mesh_->GetPosition(v);

        /*
         * Convert the position to a vec3.
         */
        glm::vec3 p = {point[0], point[1], point[2]};

        /*
         * Calculate the new center.
         */
        center = (float)count / (float)(count + 1) * center + p / (float)(count + 1);

        /*
         * Increment the count.
         */
        count++;
    }

    return center;
}

/**
 * @brief Applies the vertex center operation to the current selection.
 * @param vertices Vertex data in traversal order.
 * @param count Number of entries to process.
 * @return Vertex center.
 */
glm::vec3 OP::VertexCenter(const Vertex* vertices, size_t count) const {
    if (nullptr == vertices || 0 == count) {
        return glm::vec3(0, 0, 0);
    }

    assert(mesh_);

    /*
     * Initialize the center to 0,0,0.
     */
    glm::vec3 center = {0, 0, 0};

    /*
     * Initialize the count to 0.
     */
    int vCount = 0;

    for (size_t i = 0; i < count; ++i) {
        auto v = vertices[i];

        if (!mesh_->IsValid(v) || mesh_->IsDeleted(v)) {
            continue;
        }

        /*
         * Position.
         */
        const auto& point = mesh_->GetPosition(v);

        glm::vec3 p = {point[0], point[1], point[2]};

        center = (float)vCount / (float)(vCount + 1) * center + p / (float)(vCount + 1);

        vCount++;
    }

    return center;
}

}
