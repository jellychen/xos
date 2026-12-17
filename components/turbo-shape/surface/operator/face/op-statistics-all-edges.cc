/**
 * @file op-statistics-all-edges.cc
 * @brief Op statistics all edges for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Applies the statistics all edges operation to the current selection.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param edges Edges participating in the operation.
 * @return True if the requested operation succeeds.
 */
bool OP::StatisticsAllEdges(const Face* faces, size_t count, std::vector<Edge>& edges) const {
    assert(mesh_);
    if (nullptr == faces || 0 == count) {
        return false;
    }

    std::vector<bool> edgeBitMask;
    edgeBitMask.resize(mesh_->EdgesSize(), false);

    for (size_t i = 0; i < count; ++i) {
        auto f = faces[i];
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        for (auto h : mesh_->Halfedges(f)) {
            assert(mesh_->IsValid(h) && !mesh_->IsDeleted(h));
            auto e = mesh_->GetEdge(h);
            assert(mesh_->IsValid(e) && !mesh_->IsDeleted(e));

            if (edgeBitMask[e.Index()]) {
                continue;
            }
            edgeBitMask[e.Index()] = true;

            edges.emplace_back(e);
        }
    }

    return true;
}

}
