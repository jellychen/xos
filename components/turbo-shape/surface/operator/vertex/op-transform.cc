/**
 * @file op-transform.cc
 * @brief Op transform for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Applies a transformation to the specified geometry.
 * @param matrix Transformation matrix.
 * @return True if the requested operation succeeds.
 */
bool OP::Transform(const glm::mat4& matrix) {
    assert(mesh_);

    for (auto v : mesh_->Vertices()) {
        const auto& position = mesh_->GetPosition(v);

        auto p3 = glm::vec3(position[0], position[1], position[2]);

        /*
         * Multiply the matrix with the vector.
         */
        auto p4 = matrix * glm::vec4(p3, 1.0);

        /*
         * Divide the vector by the w component.
         */
        p3.x = p4.x / p4.w;
        p3.y = p4.y / p4.w;
        p3.z = p4.z / p4.w;

        mesh_->SetPosition(v, Point(p3.x, p3.y, p3.z));
    }

    return true;
}

/**
 * @brief Applies a transformation to the specified geometry.
 * @param vertices Vertex data in traversal order.
 * @param count Number of entries to process.
 * @param matrix Transformation matrix.
 * @return True if the requested operation succeeds.
 */
bool OP::Transform(const Vertex* vertices, size_t count, const glm::mat4& matrix) {
    assert(mesh_);
    if (nullptr == vertices || 0 == count) {
        return false;
    }

    for (size_t i = 0; i < count; ++i) {
        auto v = vertices[i];
        if (!mesh_->IsValid(v) || mesh_->IsDeleted(v)) {
            continue;
        }

        const auto& position = mesh_->GetPosition(v);
        auto        p3       = glm::vec3(position[0], position[1], position[2]);
        auto        p4       = matrix * glm::vec4(p3, 1.0);
        p3.x                 = p4.x / p4.w;
        p3.y                 = p4.y / p4.w;
        p3.z                 = p4.z / p4.w;

        mesh_->SetPosition(v, Point(p3.x, p3.y, p3.z));
    }

    return true;
}

}
