/**
 * @file op-triangulate.cc
 * @brief Op triangulate for halfedge mesh.
 */

#include "op.h"

#include "surface/algorithms/normals.h"
#include "surface/algorithms/triangularization.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Decomposes the supplied polygons into triangles.
 * @return True if the requested operation succeeds.
 */
bool OP::Triangulate() {
    if (!mesh_ || !mesh_->FacesCount()) {
        return false;
    }
    auto candidate = mesh_->MakeSnapshot();
    if (!Surface::Detail::SplitPolygons(*candidate)) {
        return false;
    }
    if (candidate->FacesCount() == mesh_->FacesCount()) {
        return true;
    }
    if (!RefreshEditNormals(*candidate)) {
        return false;
    }
    *mesh_ = *candidate;
    return true;
}

}
