/**
 * @file op-statistics-all-vertices.cc
 * @brief Op statistics all vertices for halfedge mesh.
 */

#include "op.h"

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

    std::vector<bool> vertexBitMask;
    vertexBitMask.resize(mesh_->VerticesSize(), false);

    for (size_t i = 0; i < count; ++i) {
        auto f = faces[i];
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        for (auto v : mesh_->Vertices(f)) {
            assert(mesh_->IsValid(v) && !mesh_->IsDeleted(v));

            if (vertexBitMask[v.Index()]) {
                continue;
            }
            vertexBitMask[v.Index()] = true;

            vertices.emplace_back(v);
        }
    }

    return true;
}

}
