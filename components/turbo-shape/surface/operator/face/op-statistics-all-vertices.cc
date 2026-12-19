/**
 * @file op-statistics-all-vertices.cc
 * @brief Op statistics all vertices for halfedge mesh.
 */

#include "op.h"

#include "surface/operator/selection-marks.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Applies the statistics all vertices operation to the current selection.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @param vertices Vertex data in traversal order.
 * @return True if the requested operation succeeds.
 */
bool OP::StatisticsAllVertices(const Face* faces, size_t count, std::vector<Vertex>& vertices)
    const {
    assert(mesh_);
    if (nullptr == faces || 0 == count) {
        return false;
    }

    /*
     * A manifold face has a simple loop. No global vertex mask is needed
     * for a single polygon, including on very large mirrored cages.
     */
    if (count == 1) {
        if (mesh_->Available(*faces)) {
            for (auto vertex : mesh_->Vertices(*faces)) {
                vertices.push_back(vertex);
            }
        }
        return true;
    }

    Surface::Detail::SelectionMarks seen;
    for (size_t i = 0; i < count; ++i) {
        auto f = faces[i];
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        for (auto v : mesh_->Vertices(f)) {
            assert(mesh_->IsValid(v) && !mesh_->IsDeleted(v));

            if (seen.Insert(v.Index())) {
                vertices.emplace_back(v);
            }
        }
    }

    return true;
}

}
