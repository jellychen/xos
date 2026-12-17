/**
 * @file op-dissolve-all-not-border.cc
 * @brief Op dissolve all not border for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Retrieves the dissolve all not border of the edge editing operation.
 * @return True if the requested operation succeeds.
 */
bool OP::DissolveAllNotBorder() {
    assert(mesh_);

    bool findBoundary = false;
    for (auto e : mesh_->Edges()) {
        if (mesh_->IsBoundary(e)) {
            findBoundary = true;
            break;
        }
    }

    if (!findBoundary) {
        return false;
    }

    for (auto e : mesh_->Edges()) {
        if (mesh_->IsBoundary(e)) {
            continue;
        }
        mesh_->RemoveEdge(e);
    }

    return true;
}

}
