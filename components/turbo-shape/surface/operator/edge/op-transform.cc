/**
 * @file op-transform.cc
 * @brief Op transform for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Applies a transformation to the specified geometry.
 * @param edges Edges participating in the operation.
 * @param count Number of entries to process.
 * @param matrix Transformation matrix.
 * @return True if the requested operation succeeds.
 */
bool OP::Transform(const Edge* edges, size_t count, const glm::mat4& matrix) {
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
        assert(mesh_->IsValid(h0) || !mesh_->IsDeleted(h0));
        auto h1 = mesh_->OppositeHalfedge(h0);
        assert(mesh_->IsValid(h1) || !mesh_->IsDeleted(h1));

        auto v0 = mesh_->ToVertex(h0);
        if (sets.end() == sets.find(v0)) {
            sets.insert(v0);
        }

        auto v1 = mesh_->ToVertex(h1);
        if (sets.end() == sets.find(v1)) {
            sets.insert(v1);
        }
    }

    for (auto& v : sets) {
        auto p0 = ToGLM(mesh_->GetPosition(v));
        auto p4 = matrix * glm::vec4(p0, 1.0);
        p0.x    = p4.x / p4.w;
        p0.y    = p4.y / p4.w;
        p0.z    = p4.z / p4.w;

        mesh_->SetPosition(v, Point(p0.x, p0.y, p0.z));
    }

    return true;
}

}
