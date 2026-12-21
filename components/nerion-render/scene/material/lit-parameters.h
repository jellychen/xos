/**
 * @file lit-parameters.h
 * @brief Surface settings shared by lit mesh materials.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_LIT_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_LIT_PARAMETERS_H

#include "../../core/color.h"
#include "../../core/vec2.h"
#include "normal-map-space.h"
#include "../texture.h"

namespace XOS::Nerion {

/**
 * @brief Set per-pixel surface normals, emissive color and cutout coverage on a lit material.
 */
struct MeshLitParameters {
    /**
     * @brief Optional linear texture. RGB encodes XYZ except for packed height gradients.
     */
    std::shared_ptr<const Texture> normal_map_;

    /**
     * @brief Coordinate system for the decoded normal.
     */
    NormalMapSpace normal_map_space_{NormalMapSpace::TANGENT};

    /**
     * @brief XY tangent multipliers. For a height gradient, X is the normal blend
     * strength and Y is signed scene distance per packed derivative unit.
     */
    Vec2 normal_scale_{1, 1};

    /**
     * @brief Linear red-channel height texture for bump shading when normalMap is empty.
     */
    std::shared_ptr<const Texture> bump_map_;

    /**
     * @brief Surface-gradient multiplier for bump shading.
     */
    float bump_scale_{1};

    /**
     * @brief Linear red-channel height texture sampled at vertices along their supplied normals.
     */
    std::shared_ptr<const Texture> displacement_map_;

    /**
     * @brief Multiplier for sampled vertex height, in geometry-local units.
     */
    float displacement_scale_{1};

    /**
     * @brief Constant displacement offset when a displacement texture is bound.
     */
    float displacement_bias_{};

    /**
     * @brief Linear RGB emission multiplied by the optional emissive texture.
     */
    Color emissive_{0, 0, 0, 1};

    /**
     * @brief Optional emissive color texture, typically encoded as sRGB.
     */
    std::shared_ptr<const Texture> emissive_map_;

    /**
     * @brief Multiplier for emitted light. One preserves the emissive color.
     */
    float emissive_intensity_{1};

    /**
     * @brief Discard samples below this base alpha. Zero disables the cutout test.
     */
    float alpha_test_{};

    /**
     * @brief Enable shading on back faces and reverse the shading normal on them.
     */
    bool double_sided_{};
};

}  // namespace XOS::Nerion
#endif
