/**
 * @file op-merge.cc
 * @brief Op merge for halfedge mesh.
 */

#include "op.h"

#include "surface/scoped-recycler.h"
#include "op-merge-context.h"

#include <unordered_set>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Combines the selected elements into one result.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param context Shared operation merge context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Merge(const Face* faces, size_t count, std::shared_ptr<OPMergeContext> context) {
    if (!mesh_ || !faces || !count || (context && context->related_mesh_ != mesh_)) {
        return false;
    }

    /*
     * Two adjacent faces need just one splice. RemoveEdge checks the shared
     * link before writing, including contacts elsewhere on either ring.
     */
    if (count == 2) {
        const auto a = faces[0];
        const auto b = faces[1];
        if (a == b || !mesh_->Available(a) || !mesh_->Available(b)) {
            return false;
        }
        for (const auto side : mesh_->Halfedges(a)) {
            if (mesh_->GetFace(mesh_->OppositeHalfedge(side)) != b) {
                continue;
            }
            const auto                            edge = mesh_->GetEdge(side);
            const auto                            kept = mesh_->GetFace(edge, 1);
            const Surface::Detail::ScopedRecycler scope;
            if (!mesh_->RemoveEdge(edge)) {
                return false;
            }
            if (context) {
                context->faces_.assign(1, kept);
            }
            return true;
        }
        return false;
    }

    std::unordered_set<IndexType> selected;
    selected.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        auto f = faces[i];
        if (!mesh_->Available(f)) {
            return false;
        }
        selected.insert(f.Index());
    }

    std::vector<Edge>             willRemoveEdges;
    std::unordered_set<IndexType> seenEdges;

    for (size_t i = 0; i < count; ++i) {
        auto f = faces[i];
        for (auto h : mesh_->Halfedges(f)) {
            assert(mesh_->IsValid(f) && !mesh_->IsDeleted(f));

            auto opposite = mesh_->OppositeHalfedge(h);
            assert(mesh_->IsValid(opposite) && !mesh_->IsDeleted(opposite));
            if (mesh_->IsBoundary(opposite)) {
                continue;
            }

            auto oppositeFace = mesh_->GetFace(opposite);
            assert(mesh_->IsValid(oppositeFace) && !mesh_->IsDeleted(oppositeFace));
            const auto edge = mesh_->GetEdge(h);
            if (selected.contains(oppositeFace.Index()) && seenEdges.insert(edge.Index()).second) {
                willRemoveEdges.push_back(edge);
            }
        }
    }

    if (willRemoveEdges.empty()) {
        return false;
    }

    /*
     * An early removal can invalidate a later edge. Publish only after the
     * local link condition has succeeded at every removal.
     */
    const Surface::Detail::ScopedRecycler scope;
    auto                                  candidate = mesh_->MakeSnapshot();
    for (auto e : willRemoveEdges) {
        if (!candidate->Available(e) || !candidate->RemoveEdge(e)) {
            return false;
        }
    }
    std::vector<Face> remaining;
    if (context) {
        for (size_t i = 0; i < count; ++i) {
            auto f = faces[i];
            if (candidate->Available(f) && selected.erase(f.Index())) {
                remaining.push_back(f);
            }
        }
    }
    mesh_->SwapState(*candidate);
    if (context) {
        context->faces_ = std::move(remaining);
    }
    return true;
}

}
