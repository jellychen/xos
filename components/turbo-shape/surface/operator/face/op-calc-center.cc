/**
 * @file op-calc-center.cc
 * @brief Op calc center for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Computes the geometric center in model coordinates.
 * @param face Face to process.
 * @return Position in model coordinates.
 */
glm::vec3 OP::CalcCenter(const Face face) const {
    assert(mesh_);
    if (!mesh_->IsValid(face) || mesh_->IsDeleted(face)) {
        return {0, 0, 0};
    }

    glm::vec3 p = {0, 0, 0};

    size_t num = 0;

    for (auto v : mesh_->Vertices(face)) {
        ++num;
        p += ToGLM(mesh_->GetPosition(v));
    }

    assert(num > 0);
    p.x /= num;
    p.y /= num;
    p.z /= num;

    return p;
}

/**
 * @brief Computes the geometric center in model coordinates.
 * @param faces Faces participating in the operation.
 * @param count Number of entries to process.
 * @return Position in model coordinates.
 */
glm::vec3 OP::CalcCenter(const Face* faces, size_t count) const {
    assert(mesh_);
    if (nullptr == faces || 0 == count) {
        return {0, 0, 0};
    }

    glm::vec3 p = {0, 0, 0};

    size_t num = 0;

    for (size_t i = 0; i < count; ++i) {
        auto f = faces[i];
        if (!mesh_->IsValid(f) || mesh_->IsDeleted(f)) {
            continue;
        }

        ++num;
        p += CalcCenter(f);
    }

    if (0 == num) {
        return {0, 0, 0};
    }

    p.x /= num;
    p.y /= num;
    p.z /= num;

    return p;
}

}
