/**
 * @file op-collapse.cc
 * @brief Op collapse for halfedge mesh.
 */

#include "op.h"

#include "surface/operator/edge/op.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Collapses a directed edge into its target vertex.
 * @param face Face to process.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
bool OP::Collapse(const Face face, Vertex* result) {
    if (!mesh_ || !mesh_->Available(face)) {
        return false;
    }

    auto                candidate = mesh_->MakeSnapshot();
    EdgeOps::OP         edgeOp(candidate);
    std::vector<Vertex> vertices;
    for (auto vertex : candidate->Vertices(face)) {
        vertices.emplace_back(vertex);
    }

    auto vertex = vertices.front();
    for (size_t i = 1; i < vertices.size(); ++i) {
        auto h = candidate->FindHalfedge(vertices[i], vertex);
        if (!h.IsValid() || !edgeOp.Collapse(h, nullptr)) {
            return false;
        }
    }

    if (!mesh_->TryCommit(*candidate)) {
        return false;
    }
    if (result) {
        *result = vertex;
    }

    return true;
}

}
