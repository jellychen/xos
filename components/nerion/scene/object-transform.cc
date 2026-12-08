/**
 * @file object-transform.cc
 * @brief Shared object transform evaluation used by drawing and simulation.
 */
#include "object-transform.h"
#include "object-3d.h"

#include <glm/ext/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#ifndef GLM_ENABLE_EXPERIMENTAL
#define GLM_ENABLE_EXPERIMENTAL
#endif
#include <glm/gtx/euler_angles.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Read the rotation representation shared by rendering and animation blending.
 * @param node Object with Euler XYZ angles or an explicit XYZW quaternion.
 * @return Rotation matrix in parent coordinates.
 */
glm::mat4 LocalRotation(const Object3D& node) {
    if (node.quaternion_) {
        const auto& [x, y, z, w] = *node.quaternion_;
        return glm::mat4_cast(glm::quat{w, x, y, z});
    }
    return glm::eulerAngleXYZ(node.rotation_.x_, node.rotation_.y_, node.rotation_.z_);
}

/**
 * @brief Construct T * Rx * Ry * Rz * S from the node's local transform.
 * @param node Scene or imported asset node being processed.
 * @return Matrix mapping local space to the parent coordinate space.
 */
glm::mat4 LocalTransform(const Object3D& node) {
    if (node.matrix_) {
        return glm::make_mat4(node.matrix_->data());
    }
    // Scaling the rotation columns preserves the affine bottom row.
    glm::mat4 transform = glm::scale(
        LocalRotation(node), {node.scale_.x_, node.scale_.y_, node.scale_.z_});
    transform[3]        = {node.position_.x_, node.position_.y_, node.position_.z_, 1.0f};
    return transform;
}

/**
 * @brief Resolve a joint's world transform independently of the order of the draw traversal.
 * @param node Scene or imported asset node being processed.
 * @return Matrix mapping local space to world space.
 */
glm::mat4 WorldTransform(const Object3D& node) {
    glm::mat4 transform = LocalTransform(node);
    for (auto* parent = node.Parent(); parent; parent = parent->Parent()) {
        transform = LocalTransform(*parent) * transform;
    }
    return transform;
}

}  // namespace XOS::Nerion::Detail
