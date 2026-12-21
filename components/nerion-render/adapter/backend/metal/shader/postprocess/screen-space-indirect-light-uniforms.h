/**
 * @file screen-space-indirect-light-uniforms.h
 * @brief CPU layout for Metal's screen-space bounce trace and bilateral resolve.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_SCREEN_SPACE_INDIRECT_LIGHT_UNIFORMS_H
#define NXR_RENDER_ADAPTER_METAL_SCREEN_SPACE_INDIRECT_LIGHT_UNIFORMS_H

#include "../../../../scene-lighting.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Packed fragment constants shared by both diffuse indirect light passes.
 */
struct ScreenSpaceIndirectLightUniforms {
    /**
     * @brief View projection and its inverse, using zero-to-one device depth.
     */
    Matrix world_to_clip_, clip_to_world_;

    /**
     * @brief Camera near/far, maximum trace range, and allowed surface thickness.
     */
    glm::vec4 trace_;

    /**
     * @brief Strength, pixel scale (negative for horizon AO), downsampling and denoise axis.
     */
    glm::vec4 resolve_;

    /**
     * @brief Orthographic flag in X, temporal diffuse rotation in Y and extra returns in Z.
     */
    glm::vec4 projection_;
};

}  // namespace XOS::Nerion::Detail
#endif
