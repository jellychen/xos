/**
 * @file op-stitched-edge.cc
 * @brief Op stitched edge for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::UVOps {

/**
 * @brief Marks the stitched edge.
 * @param e Edge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::MarkStitchedEdge(const Edge& e) {
    return MarkStitchedEdge(&e, 1);
}

/**
 * @brief Marks the stitched edge.
 * @param e Edge handle in the active mesh.
 * @param count Number of entries to process.
 * @return True if the requested operation succeeds.
 */
bool OP::MarkStitchedEdge(const Edge* e, size_t count) {
    assert(mesh_);
    if (nullptr == e || 0 == count) {
        return false;
    }

    for (size_t i = 0; i < count; ++i) {
        const auto& edge = e[i];
        if (!mesh_->IsValid(edge) || mesh_->IsDeleted(edge)) {
            continue;
        }
        edge_stitched_.Set(edge, true);
        has_stitched_ = true;
    }

    return true;
}

}
