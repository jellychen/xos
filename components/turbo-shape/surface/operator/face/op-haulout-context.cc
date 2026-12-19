/**
 * @file op-haulout-context.cc
 * @brief Op haulout context for halfedge mesh.
 */

#include "op-haulout-context.h"

#include <cmath>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation haulout context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPHauloutContext::OPHauloutContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Checks whether the operation haulout context contains no elements.
 * @return True when the active range is empty.
 */
bool OPHauloutContext::Empty() const {
    return !related_mesh_ || vs_.empty();
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float OPHauloutContext::Offset() const {
    return offset_;
}

/**
 * @brief Moves the captured vertices from their starting positions without rebuilding walls.
 * @param offset Displacement or starting offset.
 * @return True on success, false if the input or operation is invalid.
 */
bool OPHauloutContext::SetOffset(float offset) {
    if (vs_.empty() || related_mesh_->VerticesSize() != vertex_slots_ || !std::isfinite(offset) ||
        offset == 0.0f || Base::Equal(offset_, offset)) {
        return false;
    }
    for (const auto& item : vs_) {
        const auto p = item.start_position_ + offset * item.dir_;
        related_mesh_->SetPosition(item.vertex_, Point(p.x, p.y, p.z));
    }
    offset_ = offset;
    return true;
}

}
