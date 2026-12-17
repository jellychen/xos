/**
 * @file op-drift-context.cc
 * @brief Op drift context for halfedge mesh.
 */

#include "op-drift-context.h"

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
    assert(related_mesh_);
    if (XOS::TS::Base::Equal(percent_offset_, percentOffset)) {
        return;
    }

    percent_offset_ = percentOffset;

    for (const auto& v : vs_) {
        auto p = v.start_position_;
        if (percent_offset_ <= 0) {
            p += fabs(percent_offset_) * v.dir_l_;
        } else {
            p += fabs(percent_offset_) * v.dir_r_;
        }
        related_mesh_->SetPosition(v.vertex_, Point(p.x, p.y, p.z));
    }
}

}
