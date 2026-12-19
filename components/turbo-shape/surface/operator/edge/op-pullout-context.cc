/**
 * @file op-pullout-context.cc
 * @brief Transforms the vertices on the newly connected rim.
 */

#include "op-pullout-context.h"

#include "base/math/matrix.h"

#include <cmath>

namespace XOS::TS::Surface::EdgeOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation pullout context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is invalid.
 */
OPPulloutContext::OPPulloutContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is invalid");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Positions all new corners relative to the original boundary.
 * @param matrix Absolute transform from the source rim.
 * @return True if the resulting strip is valid and has been committed.
 */
bool OPPulloutContext::SetTransform(const glm::mat4& matrix) {
    return Apply(matrix, false);
}

/**
 * @brief Moves the strip incrementally from its last position.
 * @param matrix Additional transform in model coordinates.
 * @return True if all corners moved to a valid configuration.
 */
bool OPPulloutContext::Transform(const glm::mat4& matrix) {
    return Apply(matrix, true);
}

/**
 * @brief Applies a finite transformation to the original or most recent strip.
 * @param matrix Requested transformation.
 * @param cumulative Use the latest vertex positions as the transformation input.
 * @return True after publishing a changed strip with one fan per vertex.
 */
bool OPPulloutContext::Apply(const glm::mat4& matrix, bool cumulative) {
    if (vs_.empty() || related_mesh_->VerticesSize() != vertex_slots_ || Math::IsIdentity(matrix)) {
        return false;
    }
    bool changed = false;
    for (size_t i = 0; i < vs_.size(); ++i) {
        const auto& item    = vs_[i];
        const auto  current = ToGLM(related_mesh_->GetPosition(item.vertex_));
        const auto  p       = Math::Transform(matrix, cumulative ? current : item.start_, true);
        if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) {
            return false;
        }
        targets_[i] = Point(p.x, p.y, p.z);
        changed |= current != p;
    }
    if (changed) {
        for (size_t i = 0; i < vs_.size(); ++i) {
            related_mesh_->SetPosition(vs_[i].vertex_, targets_[i]);
        }
    }
    return changed;
}

}
