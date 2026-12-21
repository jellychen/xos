/**
 * @file object-transform.h
 * @brief Scene transforms shared by import, rendering, and physics.
 */

#ifndef NXR_RENDER_SCENE_OBJECT_TRANSFORM_H
#define NXR_RENDER_SCENE_OBJECT_TRANSFORM_H

#include <glm/mat4x4.hpp>

namespace XOS::Nerion {

class Object3D;

namespace Detail {

/**
 * @brief Resolve a node's quaternion override or authored Euler XYZ rotation.
 * @param node Object supplying the two alternative rotation representations.
 * @return Rotation matrix without translation, scale or a matrix override.
 */
[[nodiscard]] glm::mat4 LocalRotation(const Object3D& node);

/**
 * @brief Evaluate an Object3D's explicit matrix or its local translation, rotation, and scale.
 */
[[nodiscard]] glm::mat4 LocalTransform(const Object3D& node);

/**
 * @brief Walk from this object to the root, composing all local transforms.
 */
[[nodiscard]] glm::mat4 WorldTransform(const Object3D& node);

}  // namespace Detail
}  // namespace XOS::Nerion
#endif
