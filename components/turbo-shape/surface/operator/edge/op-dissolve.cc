/**
 * @file op-dissolve.cc
 * @brief Op dissolve for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Applies the dissolve operation to the current selection.
 * @param h Halfedge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::Dissolve(Halfedge h) {
    assert(mesh_);

    if (!mesh_->IsValid(h) || mesh_->IsDeleted(h) || mesh_->IsBoundary(h)) {
        return false;
    }

    auto opposite = mesh_->OppositeHalfedge(h);
    if (mesh_->IsBoundary(opposite)) {
        return false;
    }

    /*
     * Remove the halfedge from the mesh.
     */
    return mesh_->RemoveEdge(mesh_->GetEdge(h));
}

/**
 * @brief Applies the dissolve operation to the current selection.
 * @param e Edge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::Dissolve(Edge e) {
    if (!mesh_->IsValid(e) || mesh_->IsDeleted(e) || mesh_->IsBoundary(e)) {
        return false;
    }

    return Dissolve(mesh_->GetHalfedge(e, 0));
}

}
