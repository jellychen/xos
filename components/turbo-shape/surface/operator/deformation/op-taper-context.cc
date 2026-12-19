/**
 * @file op-taper-context.cc
 * @brief Op taper context for halfedge mesh.
 */

#include "op-taper-context.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation taper context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPTaperContext::OPTaperContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Reports the current relative displacement.
 * @return Percent offset.
 */
float OPTaperContext::PercentOffset() const {
    return percent_offset_;
}

/**
 * @brief Updates the absolute taper only while its published version remains current.
 * @param offset Fraction of the precomputed displacement.
 */
void OPTaperContext::SetPercentOffset(float offset) {
    if (!std::isfinite(offset)) {
        return;
    }
    drag_.Update(
        *related_mesh_,
        vs_,
        std::clamp(offset, 0.0f, 1.0f),
        percent_offset_,
        [](const V& entry, float value) {
            return Base::IsZero(value) ? entry.start_ : entry.start_ + value * entry.dir_;
        });
}

}
