/**
 * @file op-duplicate.cc
 * @brief Inserts the duplicate edge inside its incident polygon with a finite connecting strip.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Connects the two neighboring edge midpoints on a convex side of the selection.
 * @param h Directed edge identifying the polygon, or its boundary twin.
 * @return True after inserting a duplicate with a quadrilateral strip. No two-sided face
 * is ever exposed to the caller.
 */
bool OP::Duplicate(const Halfedge h) {
    if (!mesh_ || !mesh_->Available(h)) {
        return false;
    }
    const auto side = mesh_->IsBoundary(h) ? mesh_->OppositeHalfedge(h) : h;
    const auto face = mesh_->GetFace(side);
    if (!mesh_->Available(face)) {
        return false;
    }

    /*
     * A chord across a reflex corner can leave the original polygon. Check the
     * orientation of each turn in the plane of the selected corner first.
     */
    const auto previous = mesh_->PrevHalfedge(side);
    const auto next     = mesh_->NextHalfedge(side);
    const auto turn     = [&](Halfedge edge) {
        const auto a = glm::dvec3(ToGLM(mesh_->HalfedgeDir(edge)));
        const auto b = glm::dvec3(ToGLM(mesh_->HalfedgeDir(mesh_->NextHalfedge(edge))));
        return glm::cross(a, b);
    };
    const auto normal = turn(previous);
    if (!(glm::dot(normal, turn(side)) > 0)) {
        return false;
    }
    for (const auto corner : mesh_->Halfedges(face)) {
        if (glm::dot(normal, turn(corner)) < 0) {
            return false;
        }
    }

    /*
     * Splitting both adjacent sides also updates their opposite faces and corner
     * attributes. The original selected edge and all existing vertices survive.
     */
    auto       candidate = mesh_->MakeSnapshot();
    OP         edit(candidate);
    const auto first = edit.CenterSplit(mesh_->GetEdge(previous));
    const auto last  = edit.CenterSplit(mesh_->GetEdge(next));
    if (!first.IsValid() || !last.IsValid()) {
        return false;
    }
    const auto copy = candidate->InsertEdge(face, first, last);
    if (!candidate->Available(copy)) {
        return false;
    }
    candidate->CopyEdgeCustomProperties(mesh_->GetEdge(side), candidate->GetEdge(copy));
    return mesh_->TryCommit(*candidate);
}

}
