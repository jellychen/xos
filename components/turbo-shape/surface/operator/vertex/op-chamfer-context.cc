/**
 * @file op-chamfer-context.cc
 * @brief Op chamfer context for halfedge mesh.
 */

#include "op-chamfer-context.h"

#include "surface/operator/deformation/position-edit.h"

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
    if (!(percentOffset > 0 && percentOffset < 1)) {
        return;
    }
    DeformationOps::Detail::UpdateDrag(
        *related_mesh_,
        vs_,
        percentOffset,
        percent_offset_,
        [](const V& v, float value) { return v.start_ * (1 - value) + v.end_ * value; },
        &motion_);
}

}
