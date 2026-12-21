/**
 * @file screen-diffuse-uniforms.h
 * @brief Shared projection and trace settings for portable screen-space diffuse lighting.
 */

#ifndef NXR_RENDER_ADAPTER_SCREEN_DIFFUSE_UNIFORMS_H
#define NXR_RENDER_ADAPTER_SCREEN_DIFFUSE_UNIFORMS_H

#include "pass/draw-pass.h"
#include "scene-lighting.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Matrices and vectors stored in the shader's 16-byte-aligned order.
 */
struct ScreenDiffuseUniforms {
    /**
     * @brief Project world-space rays into the native zero-to-one clip volume.
     */
    Matrix world_to_clip_;

    /**
     * @brief Reconstruct receiver world position from its centered clip depth.
     */
    Matrix clip_to_world_;

    /**
     * @brief Near and far plane, maximum ray distance and depth thickness.
     */
    glm::vec4 trace_;

    /**
     * @brief Strength, reduction ratio, projection code and diffuse ray rotation in turns.
     * @details Positive Z selects orthographic projection. Magnitude two requests additional
     * diffuse returns without changing the uniform layout or the following emitter records.
     */
    glm::vec4 resolve_;

    /**
     * @brief Pack the current scene projection and diffuse lighting controls.
     * @param pass Draw with a configured indirect-light stage.
     * @param lighting World projection and camera type for the scene.
     */
    ScreenDiffuseUniforms(const DrawPass& pass, const SceneLighting& lighting)
        : world_to_clip_(lighting.world_to_clip_), clip_to_world_(glm::inverse(world_to_clip_)) {
        const auto& effects  = *pass.screen_lighting_;
        const auto& indirect = *effects.indirect_;
        trace_               = {
            effects.near_plane_, effects.far_plane_, indirect.max_distance_, indirect.thickness_};
        resolve_ = {
            indirect.strength_,
            float(indirect.downsample_),
            lighting.eye_direction_.w,
            effects.history_ ? effects.history_->ray_rotation_ : 0.0f};
        if (indirect.screen_diffuse_multibounce_) {
            resolve_.z = lighting.eye_direction_.w > 0 ? 2.0f : -2.0f;
        }
    }
};

static_assert(sizeof(ScreenDiffuseUniforms) == 160);

}  // namespace XOS::Nerion::Detail
#endif
