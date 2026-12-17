/**
 * @file op.cc
 * @brief Op for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::StatisticsOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this statistics editing
 * operation.
 * @param mesh Shared mesh handle passed by reference.
 * @throws std::invalid_argument Nullptr == mesh_.
 */
OP::OP(std::shared_ptr<Mesh>& mesh) : mesh_(mesh) {
    if (nullptr == mesh_) {
        throw std::invalid_argument("nullptr == mesh_");
    }
}

/**
 * @brief Retrieves the count of vertices of the statistics editing operation.
 * @return Count of vertices.
 */
size_t OP::CountOfVertices() const {
    if (nullptr == mesh_) {
        return 0;
    }

    return mesh_->VerticesCount();
}

/**
 * @brief Retrieves the count of edges of the statistics editing operation.
 * @return Count of edges.
 */
size_t OP::CountOfEdges() const {
    if (nullptr == mesh_) {
        return 0;
    }

    return mesh_->EdgesCount();
}

/**
 * @brief Retrieves the count of faces of the statistics editing operation.
 * @return Count of faces.
 */
size_t OP::CountOfFaces() const {
    if (nullptr == mesh_) {
        return 0;
    }

    return mesh_->FacesCount();
}

}
