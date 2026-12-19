/**
 * @file op-contort-context.cc
 * @brief Op contort context for halfedge mesh.
 */

#include "op-contort-context.h"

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
    drag_.Update(*related_mesh_, vs_, angle, rotate_angle_, [&](const V& entry, float value) {
        if (Base::IsZero(value)) {
            return entry.start_;
        }
        const auto rotation =
            glm::rotate(glm::mat4(1), glm::radians(value) * entry.weight_, axis_of_rotation_);
        return Math::Transform(rotation, entry.start_, true);
    });
}

}
