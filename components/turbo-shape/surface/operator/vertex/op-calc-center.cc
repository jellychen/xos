/**
 * @file op-calc-center.cc
 * @brief Op calc center for halfedge mesh.
 */

#include "op.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Computes the geometric center in model coordinates.
 * @param vertices Vertex data in traversal order.
 * @return Position in model coordinates.
 */
glm::vec3 OP::CalcCenter(const std::span<const Vertex> vertices) const {
    assert(mesh_);
    if (!mesh_ || vertices.empty()) {
        return {};
    }

    glm::vec3 center(0.0F);
    size_t    availableCount = 0;
    for (const auto vertex : vertices) {
        if (!mesh_->Available(vertex)) {
            continue;
        }

        center += ToGLM(mesh_->GetPosition(vertex));
        ++availableCount;
    }
    if (availableCount == 0) {
        return {};
    }

    return center / static_cast<float>(availableCount);
}

/**
 * @brief Computes the geometric center in model coordinates.
 * @param vertices Vertex data in traversal order.
 * @param count Number of entries to process.
 * @return Position in model coordinates.
 */
glm::vec3 OP::CalcCenter(const Vertex* vertices, const size_t count) const {
    if (!vertices && count != 0) {
        return {};
    }

    return CalcCenter(std::span<const Vertex>(vertices, count));
}

}
