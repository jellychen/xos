/**
 * @file op-calc-normal.cc
 * @brief Op calc normal for halfedge mesh.
 */

#include "op.h"

#include "surface/operator/selection-normal.h"

#include "surface/operator/face/op.h"

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Computes normals from the incident geometry.
 * @param edge Edge to process.
 * @return Unit normal, or zero for a selection with no net direction.
 */
glm::vec3 OP::CalcNormal(const Edge edge) const {
    assert(mesh_);
    if (!mesh_->IsValid(edge) || mesh_->IsDeleted(edge)) {
        return {0, 0, 0};
    }

    FaceOps::OP fop(mesh_);

    glm::vec3 normal = {0, 0, 0};

    auto h0 = mesh_->GetHalfedge(edge, 0);
    assert(mesh_->IsValid(h0) && !mesh_->IsDeleted(h0));
    if (!mesh_->IsBoundary(h0)) {
        auto f = mesh_->GetFace(h0);
        assert(mesh_->IsValid(f) && !mesh_->IsDeleted(f));
        normal += fop.CalcNormal(f);
    }

    auto h1 = mesh_->OppositeHalfedge(h0);
    assert(mesh_->IsValid(h1) && !mesh_->IsDeleted(h1));
    if (!mesh_->IsBoundary(h1)) {
        auto f = mesh_->GetFace(h1);
        assert(mesh_->IsValid(f) && !mesh_->IsDeleted(f));
        normal += fop.CalcNormal(f);
    }

    return Surface::Detail::SelectionNormal(normal);
}

/**
 * @brief Computes normals from the incident geometry.
 * @param edges Edges participating in the operation.
 * @param count Number of entries to process.
 * @return Unit normal, or zero for a selection with no net direction.
 */
glm::vec3 OP::CalcNormal(const Edge* edges, size_t count) const {
    assert(mesh_);
    if (nullptr == edges || 0 == count) {
        return {0, 0, 0};
    }

    FaceOps::OP fop(mesh_);

    glm::vec3 normal = {0, 0, 0};

    size_t num = 0;

    for (size_t i = 0; i < count; ++i) {
        auto e = edges[i];
        if (!mesh_->IsValid(e) || mesh_->IsDeleted(e)) {
            continue;
        }

        glm::vec3 n = {0, 0, 0};

        auto h0 = mesh_->GetHalfedge(e, 0);
        assert(mesh_->IsValid(h0) && !mesh_->IsDeleted(h0));
        if (!mesh_->IsBoundary(h0)) {
            auto f = mesh_->GetFace(h0);
            assert(mesh_->IsValid(f) && !mesh_->IsDeleted(f));
            n += fop.CalcNormal(f);
        }

        auto h1 = mesh_->OppositeHalfedge(h0);
        assert(mesh_->IsValid(h1) && !mesh_->IsDeleted(h1));
        if (!mesh_->IsBoundary(h1)) {
            auto f = mesh_->GetFace(h1);
            assert(mesh_->IsValid(f) && !mesh_->IsDeleted(f));
            n += fop.CalcNormal(f);
        }

        ++num;
        normal += Surface::Detail::SelectionNormal(n);
    }

    if (0 == num) {
        return {0, 0, 0};
    }

    return Surface::Detail::SelectionNormal(normal);
}

}
