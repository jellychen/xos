/**
 * @file op-pullout-context.cc
 * @brief Applies rim transforms atomically, including the first displacement.
 */

#include "op-pullout-context.h"

#include "base/math/matrix.h"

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
 * @brief Preserves the last valid preview when a drag collapses an edge or a face.
 * @param matrix Requested transformation.
 * @param cumulative Use the latest vertex positions as the transformation input.
 * @return True after publishing a changed strip with one fan per vertex.
 */
bool OPPulloutContext::Apply(const glm::mat4& matrix, bool cumulative) {
    if (vs_.empty() || Math::IsIdentity(matrix) || !expected_ ||
        !related_mesh_->SharesStateWith(*expected_)) {
        return false;
    }

    auto candidate = (pending_ ? pending_ : related_mesh_)->MakeSnapshot();
    bool changed   = false;
    for (const auto& item : vs_) {
        if (!candidate->Available(item.vertex_)) {
            return false;
        }
        const auto current = ToGLM(candidate->GetPosition(item.vertex_));
        const auto next    = Math::Transform(matrix, cumulative ? current : item.start_, true);
        if (current != next) {
            candidate->SetPosition(item.vertex_, Point(next.x, next.y, next.z));
            changed = true;
        }
    }
    if (!changed || !related_mesh_->TryCommit(*candidate)) {
        return false;
    }
    expected_ = std::move(candidate);
    pending_.reset();
    return true;
}

}
