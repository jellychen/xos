/**
 * @file screen-reflection-uniforms.h
 * @brief Shared projection, environment and ray limits for the native SSR implementations.
 */

#ifndef NXR_RENDER_ADAPTER_SCREEN_REFLECTION_UNIFORMS_H
#define NXR_RENDER_ADAPTER_SCREEN_REFLECTION_UNIFORMS_H

#include "pass/draw-pass.h"
#include "scene-lighting.h"
#include "../postprocess/pass/emissive-lighting.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Columns followed by packed vectors matching the Metal and GLSL uniform layout.
 */
struct ScreenReflectionUniforms {
    /**
     * @brief Project world-space reflected rays into the zero-to-one clip volume.
     */
    Matrix world_to_clip_;

    /**
     * @brief Reconstruct a world-space receiver from its device depth.
     */
    Matrix clip_to_world_;

    /**
     * @brief World camera position or orthographic view direction.
     */
    glm::vec4 camera_;

    /**
     * @brief Environment intensity and the first two lanes of the inverse orientation.
     */
    glm::vec4 environment_;

    /**
     * @brief Camera near/far planes, maximum trace distance, and allowed surface thickness.
     */
    glm::vec4 trace_;

    /**
     * @brief Hit strength, depth sample cap, orthographic mode and correction atlas stride.
     */
    glm::vec4 weights_;

    /**
     * @brief Capture origin, box bounds and the remaining orientation lanes in the bounds’ W.
     */
    std::array<glm::vec4, 3> environment_box_;

    /**
     * @brief Projection used to address the last accepted reflection atlas.
     */
    Matrix previous_projection_{1};

    /**
     * @brief Previous world-space eye and the effective history weight.
     */
    glm::vec4 previous_eye_weight_{};

    /**
     * @brief World-space eye in XYZ and rough-reflection sample phase plus one in W.
     * @details A zero W bypasses rough-reflection prefiltering.
     */
    glm::vec4 eye_{};

    /**
     * @brief World bounds with an enable flag in minimum W and a proxy-only flag in maximum W.
     */
    std::array<glm::vec4, 2> emitter_bounds_{};

    /**
     * @brief Pack the camera and explicit SSR controls for the current opaque draw.
     * @param pass Draw whose screen-lighting settings enable reflections.
     * @param lighting Projection and environment from the same View.
     */
    ScreenReflectionUniforms(const DrawPass& pass, const SceneLighting& lighting)
        : world_to_clip_(lighting.world_to_clip_),
          clip_to_world_(glm::inverse(world_to_clip_)),
          camera_(lighting.eye_direction_.w > 0 ? lighting.eye_direction_ : lighting.camera_),
          environment_(lighting.environment_),
          environment_box_{
              lighting.environment_box_origin_,
              lighting.environment_box_minimum_,
              lighting.environment_box_maximum_} {
        const auto& effects    = *pass.screen_lighting_;
        const auto& reflection = *effects.reflections_;
        trace_                 = {
            effects.near_plane_,
            effects.far_plane_,
            reflection.max_distance_,
            reflection.thickness_};
        weights_ = {
            reflection.strength_, float(reflection.max_steps_), lighting.eye_direction_.w, 0};
        if (const auto& history = effects.reflection_history_) {
            weights_.w           = float(reflection.downsample_);
            previous_projection_ = history->previous_projection_;
            previous_eye_weight_ = history->previous_eye_weight_;
            eye_                 = lighting.camera_;
            eye_.w =
                reflection.prefilter_rough_reflections_ ? float(1 + history->sample_phase_) : 0.0f;
        }
        if (effects.reflection_emitters_) {
            emitter_bounds_ = effects.reflection_emitters_->Bounds();
        }
    }
};

static_assert(sizeof(ScreenReflectionUniforms) == 368);

}  // namespace XOS::Nerion::Detail
#endif
