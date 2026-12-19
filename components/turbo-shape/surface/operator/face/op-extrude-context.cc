/**
 * @file op-extrude-context.cc
 * @brief Op extrude context for halfedge mesh.
 */

#include "op-extrude-context.h"

#include <cmath>

namespace XOS::TS::Surface::FaceOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation extrude context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPExtrudeContext::OPExtrudeContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Checks whether the operation extrude context contains no elements.
 * @return True when the active range is empty.
 */
bool OPExtrudeContext::Empty() const {
    return !related_mesh_ || vs_.empty();
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float OPExtrudeContext::Offset() const {
    return offset_;
}

/**
 * @brief Moves the captured vertices from their starting positions without rebuilding walls.
 * @param offset Displacement or starting offset.
 * @param uniform Flag controlling uniform.
 * @return True on success, false if the input or operation is invalid.
 */
bool OPExtrudeContext::SetOffset(float offset, bool uniform) {
    if (vs_.empty() || related_mesh_->VerticesSize() != vertex_slots_ || !std::isfinite(offset) ||
        offset == 0.0f) {
        return false;
    }
    for (const auto& item : vs_) {
        const auto direction = uniform ? item.dir_uniform_ : item.dir_;
        const auto gain      = uniform ? item.dir_uniform_gain_ : item.dir_gain_;
        const auto p         = item.start_position_ + offset * direction * gain;
        related_mesh_->SetPosition(item.vertex_, Point(p.x, p.y, p.z));
    }
    offset_ = offset;
    return true;
}

}
