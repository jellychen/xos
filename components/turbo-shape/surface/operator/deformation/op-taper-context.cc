/**
 * @file op-taper-context.cc
 * @brief Op taper context for halfedge mesh.
 */

#include "op-taper-context.h"

#include "position-edit.h"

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
    if (!std::isfinite(offset) || !version_ || !related_mesh_->SharesStateWith(*version_)) {
        return;
    }
    offset = std::clamp(offset, 0.0f, 1.0f);
    if (Base::Equal(percent_offset_, offset)) {
        return;
    }
    const auto candidate =
        Detail::MapPositions(*related_mesh_, [&](Vertex vertex, const glm::vec3&) {
            const auto& entry = vs_[vertex.Index()];
            return entry.start_ + offset * entry.dir_;
        });
    if (candidate && related_mesh_->TryCommitPositions(*candidate)) {
        version_        = candidate;
        percent_offset_ = offset;
    }
}

}
