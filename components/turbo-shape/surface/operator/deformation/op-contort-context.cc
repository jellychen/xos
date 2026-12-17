/**
 * @file op-contort-context.cc
 * @brief Op contort context for halfedge mesh.
 */

#include "op-contort-context.h"

#include "position-edit.h"

namespace XOS::TS::Surface::DeformationOps {

/**
 * @brief Retains shared ownership of the mesh for the lifetime of this operation contort context.
 * @param mesh Shared mesh handle.
 * @throws std::invalid_argument Mesh is required.
 */
OPContortContext::OPContortContext(std::shared_ptr<Mesh> mesh) {
    if (!mesh) {
        throw std::invalid_argument("mesh is required");
    }
    related_mesh_ = std::move(mesh);
}

/**
 * @brief Retrieves the rotate angle.
 * @return Rotate angle.
 */
float OPContortContext::GetRotateAngle() const {
    return rotate_angle_;
}

/**
 * @brief Evaluates the absolute twist against the captured stroke instead of accumulating it.
 * @param angle Rotation at the positive endpoint in degrees.
 */
void OPContortContext::RotateTo(float angle) {
    if (!std::isfinite(angle) || !version_ || !related_mesh_->SharesStateWith(*version_) ||
        Base::Equal(rotate_angle_, angle)) {
        return;
    }
    const auto candidate =
        Detail::MapPositions(*related_mesh_, [&](Vertex vertex, const glm::vec3&) {
            const auto& entry = vs_[vertex.Index()];
            if (Base::IsZero(angle)) {
                return entry.start_;
            }
            const auto rotation =
                glm::rotate(glm::mat4(1), glm::radians(angle) * entry.weight_, axis_of_rotation_);
            return Math::Transform(rotation, entry.start_, true);
        });
    if (candidate && related_mesh_->TryCommitPositions(*candidate)) {
        version_      = candidate;
        rotate_angle_ = angle;
    }
}

}
