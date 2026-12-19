/**
 * @file op-dissolve-all-not-border.cc
 * @brief Op dissolve all not border for halfedge mesh.
 */

#include "op.h"

#include "surface/scoped-recycler.h"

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

    const Surface::Detail::ScopedRecycler scope(Surface::Detail::ScopedRecycler::Mode::Discard);
    const auto                            count = mesh_->EdgesCount();
    for (auto e : mesh_->Edges()) {
        if (!mesh_->IsBoundary(e)) {
            mesh_->RemoveEdge(e);
        }
    }
    return mesh_->EdgesCount() != count;
}

}
