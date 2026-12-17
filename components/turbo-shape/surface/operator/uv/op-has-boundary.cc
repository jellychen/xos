/**
 * @file op-has-boundary.cc
 * @brief Op has boundary for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::UVOps {

/**
 * @brief Checks for boundary.
 * @return True if boundary is available.
 */
bool OP::HasBoundary() const {
    assert(mesh_);
    for (const auto& v : mesh_->Vertices()) {
        if (mesh_->IsBoundary(v)) {
            return true;
        }
    }

    return false;
}

}
