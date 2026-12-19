/**
 * @file op-center-split.cc
 * @brief Splits edges at midpoints without overflowing coordinates.
 */

#include "op.h"

#include <cmath>
#include <numeric>

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Stages all original edges in one version and commits only a complete valid edit.
 * @return False if any edge cannot be bisected.
 */
bool OP::CenterSplit() {
    if (!mesh_ || !mesh_->EdgesCount()) {
        return false;
    }
    auto candidate = mesh_->MakeSnapshot();
    OP   edit(candidate);
    for (auto edge : mesh_->Edges()) {
        if (!edit.CenterSplit(edge).IsValid()) {
            return false;
        }
    }
    mesh_->SwapState(*candidate);
    return true;
}

/**
 * @brief Inserts an edge midpoint using the two original endpoint positions.
 * @param h Directed edge whose endpoints determine the midpoint.
 * @return New incoming side or an invalid handle without modifying the mesh.
 */
Halfedge OP::CenterSplit(const Halfedge h) {
    if (!mesh_ || !mesh_->Available(h)) {
        return {};
    }
    const auto& from = mesh_->GetPosition(mesh_->FromVertex(h));
    const auto& to   = mesh_->GetPosition(mesh_->ToVertex(h));
    Point       center;
    for (int axis = 0; axis < 3; ++axis) {
        center[axis] = std::midpoint(from[axis], to[axis]);
        if (!std::isfinite(center[axis])) {
            return {};
        }
    }
    return mesh_->InsertVertex(h, mesh_->AddVertex(center));
}

/**
 * @brief Resolves the slanted continuation only after a successful midpoint insertion.
 * @param h Directed edge to bisect.
 * @return Continuing side or an invalid handle on rejection.
 */
Halfedge OP::CenterSplitSlant(const Halfedge h) {
    const auto inserted = CenterSplit(h);
    return inserted.IsValid() ? mesh_->OppositeHalfedge(mesh_->NextHalfedge(inserted)) : Halfedge{};
}

/**
 * @brief Bisects the first directed side of an undirected edge.
 * @param e Live edge to split.
 * @return New midpoint or an invalid handle when the edge is unavailable.
 */
Vertex OP::CenterSplit(const Edge e) {
    if (!mesh_ || !mesh_->Available(e)) {
        return {};
    }
    const auto inserted = CenterSplit(mesh_->GetHalfedge(e, 0));
    return inserted.IsValid() ? mesh_->ToVertex(inserted) : Vertex{};
}

}
