/**
 * @file op-chamfer-context.cc
 * @brief Op chamfer context for halfedge mesh.
 */

#include "op-chamfer-context.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation chamfer context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPChamferContext::OPChamferContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Reports the current relative displacement.
 * @return Percent offset.
 */
float OPChamferContext::PercentOffset() const {
    return percent_offset_;
}

/**
 * @brief Updates the displacement relative to the reference length.
 * @param percentOffset Relative offset as a fraction of the reference length.
 */
void OPChamferContext::SetPercentOffset(float percentOffset) {
    assert(related_mesh_);

    if (!(percentOffset > 0 && percentOffset < 1) || percent_offset_ == percentOffset) {
        return;
    }

    for (const auto& corner : vs_) {
        if (!related_mesh_->Available(corner.vertex_)) {
            return;
        }
    }
    percent_offset_ = percentOffset;

    for (const auto& v : vs_) {
        auto p = v.start_ * (1 - percent_offset_) + v.end_ * percent_offset_;

        related_mesh_->SetPosition(v.vertex_, Point(p.x, p.y, p.z));
    }
}

}
