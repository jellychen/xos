/**
 * @file op-dissolve.cc
 * @brief Dissolves a shared edge by joining two simple face rings.
 */

#include "op.h"

#include "surface/scoped-recycler.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Applies the dissolve operation to the current selection.
 * @param h Halfedge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::Dissolve(Halfedge h) {
    if (!mesh_ || !mesh_->Available(h) || mesh_->IsBoundary(h)) {
        return false;
    }

    /*
     * IsRemovalOk inside RemoveEdge requires two distinct faces sharing only
     * the selected edge and its endpoints. Splicing their remaining paths
     * yields a simple ring and joins two consecutive wedges at each endpoint.
     */
    const Surface::Detail::ScopedRecycler scope(Surface::Detail::ScopedRecycler::Mode::Discard);
    return mesh_->RemoveEdge(mesh_->GetEdge(h));
}

/**
 * @brief Applies the dissolve operation to the current selection.
 * @param e Edge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::Dissolve(Edge e) {
    if (!mesh_ || !mesh_->Available(e) || mesh_->IsBoundary(e)) {
        return false;
    }

    return Dissolve(mesh_->GetHalfedge(e, 0));
}

}
