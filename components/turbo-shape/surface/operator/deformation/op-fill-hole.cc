/**
 * @file op-fill-hole.cc
 * @brief Op fill hole for halfedge mesh.
 */

#include "op.h"

#include "surface/scoped-recycler.h"
#include "surface/algorithms/hole-filling.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Caps a simple boundary while keeping the original polygon loop.
 * @param h Halfedge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::FillHole(const Halfedge h) {
    if (!mesh_ || !mesh_->Available(h) || !mesh_->IsBoundary(h)) {
        return false;
    }

    /*
     * A manifold boundary already stores the required winding and every
     * next/previous link. Closing its unique gap at each vertex keeps the
     * current outgoing handle valid. AddFace would rediscover the same loop.
     */
    const auto next = mesh_->NextHalfedge(h);
    if (next == h || mesh_->NextHalfedge(next) == h) {
        return false;
    }

    const Surface::Detail::ScopedRecycler scope;
    const auto                            face = mesh_->NewFace();
    mesh_->SetHalfedge(face, h);
    auto current = h;
    do {
        mesh_->SetFace(current, face);
        current = mesh_->NextHalfedge(current);
    } while (current != h);
    return true;
}

/**
 * @brief Applies the fill hole advanced operation to the current selection.
 * @param h Halfedge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::FillHoleAdvanced(const Halfedge h) {
    if (!mesh_ || !mesh_->Available(h) || !mesh_->IsBoundary(h)) {
        return false;
    }

    /*
     * Refinement may fail after inserting part of the cap. Keep the intermediate
     * triangles off the live version until the original opening has been filled.
     */
    const Surface::Detail::ScopedRecycler scope;
    auto                                  candidate = mesh_->MakeSnapshot();
    try {
        Surface::FillHole(*candidate, h);
    } catch (const std::runtime_error&) {
        return false;
    }
    if (!candidate->Available(h) || candidate->IsBoundary(h)) {
        return false;
    }
    mesh_->SwapState(*candidate);
    return true;
}

}
