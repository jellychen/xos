/**
 * @file op-extrusion-context.cc
 * @brief Op extrusion context for halfedge mesh.
 */

#include "op-extrusion-context.h"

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
    if (!std::isfinite(offset) || offset == 0 || offset_ == offset || !expected_ ||
        !related_mesh_->SharesStateWith(*expected_)) {
        return;
    }

    for (const auto& item : vs_) {
        if (!related_mesh_->Available(item.vertex_)) {
            return;
        }
    }
    auto candidate = related_mesh_->MakeSnapshot();

    for (const auto& i : vs_) {
        auto& v = i.vertex_;
        auto  p = i.dir_ * offset + i.start_;
        candidate->SetPosition(v, Point(p.x, p.y, p.z));
    }
    if (!related_mesh_->TryCommit(*candidate)) {
        return;
    }
    expected_ = std::move(candidate);
    offset_   = offset;
}

}
