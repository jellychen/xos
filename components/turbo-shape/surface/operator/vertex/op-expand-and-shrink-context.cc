/**
 * @file op-expand-and-shrink-context.cc
 * @brief Op expand and shrink context for halfedge mesh.
 */

#include "op-expand-and-shrink-context.h"

#include "surface/operator/deformation/position-edit.h"

namespace XOS::TS::Surface::VertexOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation expand and shrink
 * context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPExpandAndShrinkContext::OPExpandAndShrinkContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Updates the offset.
 * @param offset Displacement or starting offset.
 */
void OPExpandAndShrinkContext::SetSelectionOffset(float offset) {
    DeformationOps::Detail::UpdateDrag(
        *related_mesh_,
        vs_,
        offset,
        offset_,
        [](const V& v, float value) { return v.start_ + v.dir_ * value; },
        &motion_);
}

}
