/**
 * @file op-merge.cc
 * @brief Op merge for halfedge mesh.
 */

#include "op.h"

#include "op-merge-context.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Combines the selected elements into one result.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param context Shared operation merge context handle.
 * @return True if the requested operation succeeds.
 */
bool OP::Merge(const Face* faces, size_t count, std::shared_ptr<OPMergeContext> context) {
    assert(mesh_);
    if (nullptr == faces || 0 == count) {
        return false;
    }

    std::vector<bool> facesBitFlag;
    facesBitFlag.resize(mesh_->FacesSize(), false);
    std::vector<bool> edgesBitFlag;
    edgesBitFlag.resize(mesh_->EdgesSize(), false);

    for (size_t i = 0; i < count; ++i) {
        auto f = faces[i];
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }
        facesBitFlag[f.Index()] = true;
    }

    std::vector<Edge> willRemoveEdges;

    for (size_t i = 0; i < count; ++i) {
        auto f = faces[i];
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        for (auto h : mesh_->Halfedges(f)) {
            assert(mesh_->IsValid(f) && !mesh_->IsDeleted(f));

            auto opposite = mesh_->OppositeHalfedge(h);
            assert(mesh_->IsValid(opposite) && !mesh_->IsDeleted(opposite));
            if (mesh_->IsBoundary(opposite)) {
                continue;
            }

            auto oppositeFace = mesh_->GetFace(opposite);
            assert(mesh_->IsValid(oppositeFace) && !mesh_->IsDeleted(oppositeFace));
            if (!facesBitFlag[oppositeFace.Index()]) {
                continue;
            }

            auto e = mesh_->GetEdge(h);
            assert(mesh_->IsValid(e) && !mesh_->IsDeleted(e));

            if (!edgesBitFlag[e.Index()]) {
                willRemoveEdges.emplace_back(e);

                edgesBitFlag[e.Index()] = true;
            }
        }
    }

    for (auto e : willRemoveEdges) {
        assert(mesh_->IsValid(e) && !mesh_->IsDeleted(e));
        mesh_->RemoveEdge(e);
    }

    if (context) {
        for (size_t i = 0; i < count; ++i) {
            auto f = faces[i];
            if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
                continue;
            }
            context->faces_.emplace_back(f);
        }
    }

    return true;
}

}
