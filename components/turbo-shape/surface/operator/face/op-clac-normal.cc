/**
 * @file op-clac-normal.cc
 * @brief Op clac normal for halfedge mesh.
 */

#include "op.h"

#include "surface/operator/selection-normal.h"

#include "surface/algorithms/normals.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Computes normals from the incident geometry.
 * @return True if the requested operation succeeds.
 */
bool OP::CalcNormal() {
    assert(mesh_);
    mesh_->MakeEffectiveFacesNormal();
    return true;
}

/**
 * @brief Computes normals from the incident geometry.
 * @param face Face to process.
 * @return Unit normal, or zero for a selection with no net direction.
 * @throws std::runtime_error Invalid mesh or face.
 */
glm::vec3 OP::CalcNormal(const Face face) {
    if (!mesh_ || !mesh_->IsValid(face) || mesh_->IsDeleted(face)) {
        throw std::runtime_error("Invalid mesh or face");
    }

    return ToGLM(FaceNormal(*mesh_, face));
}

/**
 * @brief Computes normals from the incident geometry.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @return Unit normal, or zero for a selection with no net direction.
 */
glm::vec3 OP::CalcNormal(const Face* faces, size_t count) {
    assert(mesh_);
    if (nullptr == faces || 0 == count) {
        return {0, 0, 0};
    }

    glm::vec3 normal = {0, 0, 0};

    size_t num = 0;

    for (size_t i = 0; i < count; ++i) {
        auto f = faces[i];
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        ++num;
        normal += CalcNormal(f);
    }

    if (0 == num) {
        return {0, 0, 0};
    }

    return Surface::Detail::SelectionNormal(normal);
}

}
