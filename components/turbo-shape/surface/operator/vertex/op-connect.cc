/**
 * @file op-connect.cc
 * @brief Connects distinct polygon corners while preserving existing boundary edges.
 */

#include "op.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Connects two distinct vertices belonging to a common polygon.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Existing side, newly inserted chord or invalid handle for an invalid pair.
 */
Halfedge OP::Connect(const Vertex v0, const Vertex v1) {
    /*
     * A repeated endpoint resolves to the same incoming halfedge. Reject
     * before the low-level edge allocator can create a loop in release mode.
     */
    if (!mesh_ || v0 == v1) {
        return {};
    }

    /*
     * Check if v0 and v1 are valid.
     */
    if (!mesh_->IsValid(v0) || mesh_->IsDeleted(v0) || mesh_->IsIsolated(v0)) {
        return {};
    }

    if (!mesh_->IsValid(v1) || mesh_->IsDeleted(v1) || mesh_->IsIsolated(v1)) {
        return {};
    }

    auto h0 = mesh_->HalfedgePointTo(v0);
    assert(h0.IsValid());

    auto current = h0;
    while (true) {
        if (!mesh_->IsBoundary(current)) {
            auto h1 = mesh_->HalfedgePointTo(current, v1);
            if (h1.IsValid()) {
                if (mesh_->PrevHalfedge(h1) == current) {
                    return h1;
                }

                if (mesh_->NextHalfedge(h1) == current) {
                    return mesh_->OppositeHalfedge(current);
                }

                /*
                 * A valid diagonal splits one disk and adds precisely one
                 * twin pair. Never duplicate an edge from another face.
                 */
                const auto existing = mesh_->FindHalfedge(v0, v1);
                if (existing.IsValid()) {
                    return existing;
                }
                return mesh_->InsertEdge(current, h1);
            }
        }

        current = mesh_->OppositeHalfedge(mesh_->NextHalfedge(current));
        if (h0 == current) {
            break;
        }
    }

    return {};
}

}
