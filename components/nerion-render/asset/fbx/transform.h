/**
 * @file transform.h
 * @brief Node and geometry transforms authored in FBX local space.
 */

#ifndef NXR_RENDER_ASSET_FBX_TRANSFORM_H
#define NXR_RENDER_ASSET_FBX_TRANSFORM_H

#include "element.h"
#include "transform-source.h"

#include <glm/mat4x4.hpp>
#include <glm/vec3.hpp>

#include <array>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Read the three numeric components of an authored property.
 */
[[nodiscard]] glm::vec3
Vector(const Element& object, std::string_view name, glm::vec3 fallback = {});

/**
 * @brief Construct an FBX extrinsic Euler rotation from degrees and RotationOrder.
 */
[[nodiscard]] glm::mat4 Rotation(glm::vec3 degrees, int order);

/**
 * @brief Read the local TRS defaults and pivot data once for static and animated evaluation.
 * @param model FBX model record.
 * @return Cached transform properties of the model.
 */
[[nodiscard]] TransformSource ReadTransformSource(const Element& model);

/**
 * @brief Apply the editable Euler rotation between the pre and post rotations.
 * @param source Cached transform properties of the model.
 * @param rotation Editable Euler angles in degrees.
 * @return Rotation basis before scaling.
 */
[[nodiscard]] glm::mat3 LocalRotation(const TransformSource& source, glm::vec3 rotation);

/**
 * @brief Resolve the animated origin after rotating and scaling around the authored pivots.
 * @param source Cached transform properties of the model.
 * @param translation Local translation channels in scene units.
 * @param rotation Evaluated rotation basis.
 * @param scale Signed scale in model axes.
 * @return Position component of the composed transform.
 */
[[nodiscard]] glm::vec3 LocalTranslation(
    const TransformSource& source,
    glm::vec3              translation,
    const glm::mat3&       rotation,
    glm::vec3              scale);

/**
 * @brief Evaluate the authored local pose with its configured pivots.
 * @param source Cached transform properties of the model.
 * @return Local matrix before animation or parent transforms.
 */
[[nodiscard]] glm::mat4 LocalMatrix(const TransformSource& source);

/**
 * @brief Return the mesh-only transform that does not affect the model's children.
 */
[[nodiscard]] glm::mat4 GeometricMatrix(const Element& model);

/**
 * @brief Return an NXR column-major matrix with no dependence on GLM alignment options.
 */
[[nodiscard]] std::array<float, 16> MatrixArray(const glm::mat4& matrix);

}  // namespace XOS::Nerion::Detail::fbx
#endif
