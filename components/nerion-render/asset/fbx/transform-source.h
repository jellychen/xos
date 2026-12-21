/**
 * @file transform-source.h
 * @brief Caches editable FBX node properties and the static pivot transform surrounding them.
 */

#ifndef NXR_RENDER_ASSET_FBX_TRANSFORM_SOURCE_H
#define NXR_RENDER_ASSET_FBX_TRANSFORM_SOURCE_H

#include <glm/mat3x3.hpp>
#include <glm/vec3.hpp>

namespace XOS::Nerion::Detail::fbx {

/**
 * @brief Local TRS defaults and the affine factors needed to evaluate animated FBX pivots.
 */
struct TransformSource {
    /**
     * @brief Authored local translation in scene units.
     */
    glm::vec3 translation_{};
    /**
     * @brief Authored Euler angles in degrees.
     */
    glm::vec3 rotation_{};
    /**
     * @brief Signed scale in the model axes.
     */
    glm::vec3 scale_{1};
    /**
     * @brief Rotation order used for the editable Euler angles.
     */
    int order_{};
    /**
     * @brief Static joint orientation before the editable rotation.
     */
    glm::mat3 pre_{1};
    /**
     * @brief Inverted post rotation applied after the editable rotation.
     */
    glm::mat3 inverse_post_{1};
    /**
     * @brief Rotation offset and pivot before the rotation matrix.
     */
    glm::vec3 outer_offset_{};
    /**
     * @brief Offset between rotation and scale, including both pivots.
     */
    glm::vec3 inner_offset_{};
    /**
     * @brief Scale pivot removed after scaling.
     */
    glm::vec3 scale_pivot_{};
};

}  // namespace XOS::Nerion::Detail::fbx
#endif
