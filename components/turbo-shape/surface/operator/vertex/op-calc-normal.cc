/**
 * @file op-calc-normal.cc
 * @brief Op calc normal for halfedge mesh.
 */

#include "op.h"

#include "surface/operator/selection-normal.h"

#include "surface/algorithms/normals.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Computes normals from the incident geometry.
 * @return True if the requested operation succeeds.
 */
bool OP::CalcNormal() {
    assert(mesh_);
    mesh_->MakeEffectiveFacesVerticesNormal();
    return true;
}

/**
 * @brief Computes normals from the incident geometry.
 * @param vertex Vertex handle in the active mesh.
 * @return Unit normal, or zero for a selection with no net direction.
 * @throws std::runtime_error Mesh or face invalidate.
 */
glm::vec3 OP::CalcNormal(const Vertex vertex) {
    if (!mesh_ || !mesh_->IsValid(vertex) || mesh_->IsDeleted(vertex)) {
        throw std::runtime_error("Invalid mesh or vertex");
    }

    return ToGLM(VertexNormal(*mesh_, vertex));
}

/**
 * @brief Computes normals from the incident geometry.
 * @param vertices Vertex data in traversal order.
 * @param count Number of entries to process.
 * @return Unit normal, or zero for a selection with no net direction.
 */
glm::vec3 OP::CalcNormal(const Vertex* vertices, size_t count) {
    assert(mesh_);
    if (nullptr == vertices || 0 == count) {
        return {};
    }

    glm::vec3 normal = {0, 0, 0};
    size_t    num    = 0;
    for (size_t i = 0; i < count; ++i) {
        auto v = vertices[i];
        if (!mesh_->IsValid(v) || mesh_->IsDeleted(v)) {
            continue;
        }

        ++num;

        normal += CalcNormal(v);
    }

    if (0 == num) {
        return {};
    }

    return Surface::Detail::SelectionNormal(normal);
}

}
