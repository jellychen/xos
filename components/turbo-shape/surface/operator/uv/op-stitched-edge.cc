/**
 * @file op-stitched-edge.cc
 * @brief Op stitched edge for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::UVOps {

/**
 * @brief Marks the requested UV seam only if every edge is live.
 * @param e Edge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::MarkStitchedEdge(const Edge& e) {
    return MarkStitchedEdge(&e, 1);
}

/**
 * @brief Marks the requested UV seam only if every edge is live.
 * @param e Edge handle in the active mesh.
 * @param count Number of entries to process.
 * @return True if the requested operation succeeds.
 */
bool OP::MarkStitchedEdge(const Edge* e, size_t count) {
    assert(mesh_);
    if (nullptr == e || 0 == count) {
        return false;
    }

    /*
     * A bad handle must not leave earlier edges marked on the caller's chart.
     */
    for (size_t i = 0; i < count; ++i) {
        if (!mesh_->Available(e[i])) {
            return false;
        }
    }

    for (size_t i = 0; i < count; ++i) {
        edge_stitched_.Set(e[i], true);
    }
    has_stitched_ = true;

    return true;
}

}
