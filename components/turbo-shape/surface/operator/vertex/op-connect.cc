/**
 * @file op-connect.cc
 * @brief Op connect for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Applies the connect operation to the current selection.
 * @param v0 First vertex.
 * @param v1 Second vertex.
 * @return Connect.
 */
Halfedge OP::Connect(const Vertex v0, const Vertex v1) {
    if (!mesh_) {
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
