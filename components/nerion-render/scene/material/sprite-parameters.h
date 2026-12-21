/**
 * @file sprite-parameters.h
 * @brief Shared state for an unlit camera-facing surface.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_SPRITE_PARAMETERS_H
#define NXR_RENDER_SCENE_MATERIAL_SPRITE_PARAMETERS_H

#include "lit-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Configure the appearance of a Sprite around its anchor.
 */
struct SpriteParameters : private MeshLitParameters {
    /**
     * @brief Discard pixels with combined opacity below this threshold.
     */
    using MeshLitParameters::alpha_test_;

    /**
     * @brief Linear opacity map. The green channel multiplies the base map alpha.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief Counterclockwise rotation in the camera plane, in radians.
     */
    float rotation_{};

    /**
     * @brief Shrink the sprite with distance under perspective projection.
     * @details Clear this to keep the projected size independent of depth. Orthographic
     * cameras already have constant projected scale.
     */
    bool size_attenuation_{true};

    /**
     * @brief Write depth for every surviving texel, including blended ones.
     */
    bool depth_write_{true};

    /**
     * @brief Borrow the common cutout controls required by the forward binding.
     * @return Settings valid while this sprite material is alive.
     */
    [[nodiscard]] const MeshLitParameters& Surface() const noexcept {
        return *this;
    }
};

}  // namespace XOS::Nerion
#endif
