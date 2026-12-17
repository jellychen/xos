/**
 * @file op-explode.cc
 * @brief Op explode for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Retrieves the explode if non manifold of the vertex editing operation.
 * @return True if the requested operation succeeds.
 */
bool OP::ExplodeIfNonManifold() {
    if (!mesh_) {
        return false;
    }

    const size_t verticesCount = mesh_->VerticesSize();
    bool         success       = false;
    for (size_t i = 0; i < verticesCount; ++i) {
        Vertex v(i);
        if (!mesh_->Available(v)) {
            continue;
        }

        if (ExplodeIfNonManifold(v)) {
            success = true;
        }
    }

    return success;
}

/**
 * @brief Applies the explode if non manifold operation to the current selection.
 * @param vertex Vertex handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::ExplodeIfNonManifold(const Vertex& vertex) {
    if (!mesh_ || !mesh_->Available(vertex)) {
        return false;
    }

    if (mesh_->IsManifold(vertex)) {
        return false;
    }

    return mesh_->SplitBoundaryFans(vertex);
}

}
