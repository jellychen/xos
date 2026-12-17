/**
 * @file op-fill-hole.cc
 * @brief Op fill hole for halfedge mesh.
 */

#include "op.h"

#include "surface/algorithms/hole-filling.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Triangulates the selected boundary and refines the inserted patch.
 * @param h Halfedge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::FillHole(const Halfedge h) {
    if (!mesh_ || !mesh_->IsValid(h) || mesh_->IsDeleted(h) || !mesh_->IsBoundary(h)) {
        return false;
    }

    std::vector<Vertex> vertices;

    auto current = h;

    while (true) {
        vertices.emplace_back(mesh_->ToVertex(current));

        current = mesh_->NextHalfedge(current);

        if (current == h) {
            break;
        }
    }

    if (vertices.size() < 3) {
        return false;
    }

    try {
        return mesh_->AddFace(vertices).IsValid();
    } catch (...) {
    }

    return false;
}

/**
 * @brief Applies the fill hole advanced operation to the current selection.
 * @param h Halfedge handle in the active mesh.
 * @return True if the requested operation succeeds.
 */
bool OP::FillHoleAdvanced(const Halfedge h) {
    if (!mesh_ || !mesh_->IsValid(h) || mesh_->IsDeleted(h) || !mesh_->IsBoundary(h)) {
        return false;
    }

    /*
     * Call the fill_hole function to fill the hole.
     */
    Surface::FillHole(*mesh_, h);

    return true;
}

}
