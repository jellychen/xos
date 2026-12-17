/**
 * @file op-calc-center.cc
 * @brief Op calc center for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Computes the geometric center in model coordinates.
 * @param edge Edge to process.
 * @return Position in model coordinates.
 */
glm::vec3 OP::CalcCenter(const Edge edge) const {
    assert(mesh_);
    if (!mesh_->IsValid(edge) || mesh_->IsDeleted(edge)) {
        return {0, 0, 0};
    }

    auto h0 = mesh_->GetHalfedge(edge, 0);
    assert(mesh_->IsValid(h0) && !mesh_->IsDeleted(h0));
    auto h1 = mesh_->OppositeHalfedge(h0);
    assert(mesh_->IsValid(h1) && !mesh_->IsDeleted(h1));
    auto v0 = ToGLM(mesh_->GetPosition(mesh_->ToVertex(h0)));
    auto v1 = ToGLM(mesh_->GetPosition(mesh_->ToVertex(h1)));

    return (v0 + v1) * 0.5f;
}

/**
 * @brief Computes the geometric center in model coordinates.
 * @param edges Edges participating in the operation.
 * @param count Number of entries to process.
 * @return Position in model coordinates.
 */
glm::vec3 OP::CalcCenter(const Edge* edges, size_t count) const {
    assert(mesh_);
    if (nullptr == edges || 0 == count) {
        return {0, 0, 0};
    }

    glm::vec3 center = {0, 0, 0};

    size_t num = 0;

    for (size_t i = 0; i < count; ++i) {
        auto e = edges[i];
        if (!mesh_->IsValid(e) || mesh_->IsDeleted(e)) {
            continue;
        }
        ++num;
        center += CalcCenter(e);
    }

    center.x /= num;
    center.y /= num;
    center.z /= num;

    return center;
}

}
