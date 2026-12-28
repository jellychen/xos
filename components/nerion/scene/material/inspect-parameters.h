/**
 * @file inspect-parameters.h
 * @brief Editable surface settings for camera-relative studio lighting.
 */

#ifndef NXR_SCENE_MATERIAL_INSPECT_PARAMETERS_H
#define NXR_SCENE_MATERIAL_INSPECT_PARAMETERS_H

#include "normal-parameters.h"

namespace XOS::Nerion {

/**
 * @brief Configure solid viewport shading independently of scene lights and reflections.
 * @details Edit through MeshMaterial::Inspect(). After publishing a material, call
 * MarkNeedsUpdate() once after each batch of edits.
 */
struct MeshInspectParameters : MeshNormalParameters {
    /**
     * @brief Perceptual roughness in [0, 1]. Larger values broaden the studio highlights.
     */
    float roughness_ = 0.5f;

    /**
     * @brief Fraction of the base color applied to the reflection instead of diffuse light.
     */
    float metalness_{};

    /**
     * @brief Disable to show only the wrapped diffuse lobes, even on a metallic surface.
     */
    bool specular_highlights_ = true;

    /**
     * @brief Optional opacity texture. Its green channel multiplies the base coverage.
     */
    std::shared_ptr<const Texture> alpha_map_;

    /**
     * @brief Discard samples below this combined coverage before writing depth.
     */
    using MeshNormalParameters::alpha_test_;
};

}  // namespace XOS::Nerion

#endif
