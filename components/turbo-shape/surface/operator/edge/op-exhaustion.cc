/**
 * @file op-exhaustion.cc
 * @brief Separates a contiguous sector of a vertex fan and inserts a finite connecting edge.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Moves a selected sector halfway toward its neighbor centroid before joining the split.
 * @param h0 Incoming halfedge ending the retained sector.
 * @param h1 Incoming halfedge ending the moved sector.
 * @return False without mutation for adjacent cuts, disconnected sectors or collapsed geometry.
 */
bool OP::Exhaustion(const Halfedge h0, const Halfedge h1) {
    if (!mesh_ || h0 == h1 || !mesh_->Available(h0) || !mesh_->Available(h1) ||
        mesh_->ToVertex(h0) != mesh_->ToVertex(h1) ||
        (mesh_->IsBoundary(h0) && mesh_->IsBoundary(h1))) {
        return false;
    }

    /*
     * Traverse incoming sides up to and including h1. At least two incident
     * directions must remain on each side of an interior split.
     */
    const auto vertex = mesh_->ToVertex(h0);
    const auto rotate = [&](Halfedge side) {
        return mesh_->OppositeHalfedge(mesh_->NextHalfedge(side));
    };
    if (!mesh_->Available(vertex) || rotate(h0) == h1 || rotate(h1) == h0) {
        return false;
    }

    std::vector<Halfedge> sector;
    glm::dvec3            sum(0);
    for (auto side = rotate(h0);; side = rotate(side)) {
        if (!mesh_->Available(side) || side == h0 || mesh_->ToVertex(side) != vertex ||
            sector.size() >= mesh_->HalfedgesSize()) {
            return false;
        }
        sector.push_back(side);
        sum += glm::dvec3(ToGLM(mesh_->GetPosition(mesh_->FromVertex(side))));
        if (side == h1) {
            break;
        }
    }

    /*
     * A duplicate at the original coordinate would create a zero-length edge.
     * Retain the source position and use the selected incident directions to
     * locate the other endpoint in the local coordinate scale.
     */
    const auto start     = glm::dvec3(ToGLM(mesh_->GetPosition(vertex)));
    const auto end       = (start + sum / static_cast<double>(sector.size())) * 0.5;
    auto       candidate = mesh_->MakeSnapshot();
    const auto moved     = candidate->AddVertex(Point(end.x, end.y, end.z));
    candidate->CopyVertexCustomProperties(vertex, moved);
    for (const auto side : sector) {
        candidate->SetVertex(side, moved);
    }

    /*
     * Splice opposite sides of the connector into the two original face loops.
     * SetNextHalfedge maintains reciprocal predecessor links.
     */
    const auto connector = candidate->NewEdge(vertex, moved);
    const auto opposite  = candidate->OppositeHalfedge(connector);
    const auto splice    = [&](Halfedge parent, Halfedge inserted) {
        candidate->SetFace(inserted, mesh_->GetFace(parent));
        candidate->SetNextHalfedge(inserted, mesh_->NextHalfedge(parent));
        candidate->SetNextHalfedge(parent, inserted);
        candidate->CopyHalfedgeCustomProperties(parent, inserted);
    };
    splice(h0, connector);
    splice(h1, opposite);
    candidate->SetHalfedge(vertex, mesh_->NextHalfedge(h1));
    candidate->SetHalfedge(moved, opposite);
    candidate->AdjustOutgoingHalfedge(vertex);
    candidate->AdjustOutgoingHalfedge(moved);
    if (!candidate->IsManifold(vertex) || !candidate->IsManifold(moved)) {
        return false;
    }
    *mesh_ = *candidate;
    return true;
}

}
