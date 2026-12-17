/**
 * @file op-dissolve-coplanar.cc
 * @brief Op dissolve coplanar for halfedge mesh.
 */

#include "op.h"

#include "surface/algorithms/normals.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Retrieves the dissolve coplanar of the edge editing operation.
 * @return True if the requested operation succeeds.
 */
bool OP::DissolveCoplanar() {
    assert(mesh_);

    mesh_->MakeEffectiveFacesNormal();

    auto fNormal = mesh_->EnsureFaceProperty<Normal>("f:normal");

    /*
     * Create a vector to store the edges that will be removed.
     */
    std::vector<Edge> willRemoveEdges;

    /*
     * Loop through all the edges.
     */
    for (auto e : mesh_->Edges()) {
        if (mesh_->IsBoundary(e)) {
            continue;
        }

        /*
         * Get the two faces that the edge belongs to.
         */
        auto f0 = mesh_->GetFace(e, 0);
        auto f1 = mesh_->GetFace(e, 1);

        /*
         * Check if the two faces have the same normal.
         */
        if (XOS::TS::Math::Equals(ToGLM(fNormal[f0]), ToGLM(fNormal[f1]))) {
            willRemoveEdges.emplace_back(e);
        }
    }

    /*
     * Loop through all the edges.
     */
    for (auto e : willRemoveEdges) {
        mesh_->RemoveEdge(e);
    }

    return true;
}

}
