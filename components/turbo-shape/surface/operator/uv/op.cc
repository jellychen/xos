/**
 * @file op.cc
 * @brief Op for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::UVOps {

/**
 * @brief Initializes the UV editing operation from the supplied parameters.
 * @param mesh Shared mesh handle passed by reference.
 * @param copy Whether the input is copied into owned storage.
 * @throws std::invalid_argument Nullptr == mesh_.
 */
OP::OP(std::shared_ptr<Mesh>& mesh, bool copy) {
    if (nullptr == mesh) {
        throw std::invalid_argument("nullptr == mesh_");
    }

    if (copy) {
        mesh_ = mesh->MakeSnapshot();
    } else {
        mesh_ = mesh;
    }
    edge_stitched_  = mesh_->EnsureEdgeProperty<bool>("e:stitched", false);
    vertex_related_ = mesh_->EnsureVertexProperty<int>("v:related", -1);
}

}
