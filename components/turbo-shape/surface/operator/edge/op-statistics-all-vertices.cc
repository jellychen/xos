/**
 * @file op-statistics-all-vertices.cc
 * @brief Op statistics all vertices for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Applies the statistics all vertices operation to the current selection.
 * @param edges Edges participating in the operation.
 * @param count Number of entries to process.
 * @param vertices Vertex data in traversal order.
 * @return True if the requested operation succeeds.
 */
bool OP::StatisticsAllVertices(const Edge* edges, size_t count, std::vector<Vertex>& vertices)
    const {
    assert(mesh_);
    if (nullptr == edges || 0 == count) {
        return false;
    }

    std::set<Vertex> sets;

    for (size_t i = 0; i < count; ++i) {
        auto e = edges[i];
        if (!mesh_->IsValid(e) || mesh_->IsDeleted(e)) {
            continue;
        }

        auto h0 = mesh_->GetHalfedge(e, 0);
        assert(mesh_->IsValid(h0) && !mesh_->IsDeleted(h0));
        auto h1 = mesh_->OppositeHalfedge(h0);
        assert(mesh_->IsValid(h1) && !mesh_->IsDeleted(h1));

        auto v0 = mesh_->ToVertex(h0);
        if (sets.end() == sets.find(v0)) {
            sets.insert(v0);
            vertices.emplace_back(v0);
        }

        auto v1 = mesh_->ToVertex(h1);
        if (sets.end() == sets.find(v1)) {
            sets.insert(v1);
            vertices.emplace_back(v1);
        }
    }

    return true;
}

}
