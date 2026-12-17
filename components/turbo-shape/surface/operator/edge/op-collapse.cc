/**
 * @file op-collapse.cc
 * @brief Op collapse for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Collapses a directed edge into its target vertex.
 * @param h Halfedge handle in the active mesh.
 * @param result Destination for the result.
 * @return True if the requested operation succeeds.
 */
bool OP::Collapse(const Halfedge h, Vertex* result) {
    if (!mesh_ || !mesh_->Available(h) || !mesh_->IsCollapseOk(h)) {
        return false;
    }

    auto vertex = mesh_->ToVertex(h);
    mesh_->CollapseUnchecked(h);
    if (result) {
        *result = vertex;
    }

    return true;
}

}
