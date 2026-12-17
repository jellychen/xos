/**
 * @file op-triangulate.cc
 * @brief Op triangulate for halfedge mesh.
 */

#include "op.h"

#include "surface/algorithms/triangularization.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Decomposes the supplied polygons into triangles.
 * @return True if the requested operation succeeds.
 */
bool OP::Triangulate() {
    if (mesh_) {
        if (mesh_->IsTriangleMesh()) {
            return true;
        }

        Surface::Triangulate(*mesh_);

        return true;
    }

    return false;
}

}
