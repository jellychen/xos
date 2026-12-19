/**
 * @file op-drift-context.cc
 * @brief Op drift context for halfedge mesh.
 */

#include "op-drift-context.h"

#include <cmath>

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation drift context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPDriftContext::OPDriftContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Reports the current relative displacement.
 * @return Percent offset.
 */
float OPDriftContext::PercentOffset() const {
    return percent_offset_;
}

/**
 * @brief Updates the displacement relative to the reference length.
 * @param percentOffset Relative offset as a fraction of the reference length.
 */
void OPDriftContext::SetPercentOffset(float percentOffset) {
    if (vs_.empty() || percentOffset == percent_offset_ || !std::isfinite(percentOffset) ||
        std::abs(percentOffset) > 1) {
        return;
    }
    /*
     * A slide can be undone without changing the number of vertices.
     * A displaced endpoint distinguishes that case from a live selection.
     */
    const auto& v    = vs_.front();
    const auto  side = percent_offset_ < 0 ? v.dir_l_ : v.dir_r_;
    if (related_mesh_->Available(v.vertex_) &&
        ToGLM(related_mesh_->GetPosition(v.vertex_)) ==
            v.start_position_ + std::abs(percent_offset_) * side) {
        Apply(percentOffset);
    }
}

/**
 * @brief Recomputes the selected points from the original rails.
 * @param amount Absolute rail parameter.
 */
void OPDriftContext::Apply(float amount) {
    const float distance = std::abs(amount);
    for (const auto& v : vs_) {
        const auto side = amount < 0 ? v.dir_l_ : v.dir_r_;
        const auto p    = amount == 0 ? v.start_position_ : v.start_position_ + distance * side;
        related_mesh_->SetPosition(v.vertex_, Point(p.x, p.y, p.z));
    }
    normals_.Refresh(*related_mesh_);
    percent_offset_ = amount;
}

}
