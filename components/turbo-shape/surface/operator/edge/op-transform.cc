/**
 * @file op-transform.cc
 * @brief Reuses the transactional vertex transform for edge selections.
 */

#include "op.h"

#include "surface/operator/vertex/op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Applies the matrix once per unique endpoint.
 * @param edges Selected edges, borrowed for the duration of the edit.
 * @param count Number of supplied edges.
 * @param matrix Projective transformation in model coordinates.
 * @return False without publication if any handle or resulting point is invalid.
 */
bool OP::Transform(const Edge* edges, size_t count, const glm::mat4& matrix) {
    if (!mesh_ || !edges || !count) {
        return false;
    }

    /*
     * The vertex transform reads the original position even for a repeated
     * handle. There is no need to allocate a set or sort endpoint handles.
     */
    if (count == 1) {
        if (!mesh_->Available(*edges)) {
            return false;
        }
        const auto   side = mesh_->GetHalfedge(*edges, 0);
        const Vertex pair[]{mesh_->FromVertex(side), mesh_->ToVertex(side)};
        return VertexOps::OP(mesh_).Transform(pair, 2, matrix);
    }
    std::vector<Vertex> endpoints;
    endpoints.reserve(2 * std::min(count, mesh_->EdgesCount()));
    for (size_t i = 0; i < count; ++i) {
        if (!mesh_->Available(edges[i])) {
            return false;
        }
        const auto side = mesh_->GetHalfedge(edges[i], 0);
        endpoints.push_back(mesh_->FromVertex(side));
        endpoints.push_back(mesh_->ToVertex(side));
    }
    return VertexOps::OP(mesh_).Transform(endpoints.data(), endpoints.size(), matrix);
}

}
