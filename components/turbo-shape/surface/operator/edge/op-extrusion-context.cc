/**
 * @file op-extrusion-context.cc
 * @brief Op extrusion context for halfedge mesh.
 */

#include "op-extrusion-context.h"

#include <cmath>

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation extrusion
 * context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPExtrusionContext::OPExtrusionContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Provides the faces in storage or incident order.
 * @return Range borrowing the stored faces.
 */
const std::vector<Face>& OPExtrusionContext::Faces() const {
    return faces_;
}

/**
 * @brief Returns the current displacement.
 * @return Offset.
 */
float OPExtrusionContext::Offset() const {
    return offset_;
}

/**
 * @brief Updates the offset.
 * @param offset Displacement or starting offset.
 */
void OPExtrusionContext::SetOffset(float offset) {
    assert(related_mesh_);
    if (vs_.empty() || vertex_slots_ != related_mesh_->VerticesSize() || !std::isfinite(offset) ||
        offset == 0 || offset == offset_) {
        return;
    }
    for (const auto& item : vs_) {
        const auto p = item.dir_ * offset + item.start_;
        related_mesh_->SetPosition(item.vertex_, Point(p.x, p.y, p.z));
    }
    offset_ = offset;
}

}
