/**
 * @file screen-space-reflection-options.h
 * @brief Controls opaque screen-space specular reflection for one SceneView.
 */

#ifndef NXR_RENDER_POSTPROCESS_SCREEN_SPACE_REFLECTION_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_SCREEN_SPACE_REFLECTION_OPTIONS_H

namespace XOS::Nerion {

/**
 * @brief Pass to SceneView::SetScreenSpaceReflections to trace visible opaque geometry.
 */
struct ScreenSpaceReflectionOptions {
    /**
     * @brief Maximum distance traveled by a reflected ray, in scene world units.
     */
    float max_distance_{12.0f};

    /**
     * @brief Maximum assumed thickness behind each camera-visible surface, in world units.
     */
    float thickness_{0.16f};

    /**
     * @brief Weight of a fully confident hit when replacing environment specular, from 0 to 1.
     */
    float strength_{1.0f};

    /**
     * @brief Cap full-resolution depth samples along each reflected ray, from 8 to 64.
     */
    unsigned max_steps_{32};

    /**
     * @brief Trace at full (1) or half (2) of each View dimension.
     * @details Half resolution uses depth and normal guidance when reconstructing the result.
     */
    unsigned downsample_{1};

    /**
     * @brief Blend compatible reflected light from the previous update, from 0 to 0.95.
     * @details Zero disables history. A current ray must still hit before history can contribute.
     */
    float history_weight_{};

    /**
     * @brief Trace multiple rough reflection directions and reconstruct their receiver edges.
     * @details Smooth surfaces keep the narrow resolve. Enabled by the high-quality Scene preset.
     */
    bool prefilter_rough_reflections_{};

    /**
     * @brief Trace bounded world-space emissive geometry where a screen hit lacks confidence.
     * @details Rigid opaque triangles with constant emission can appear outside the View.
     * Other misses retain the scene's environment lighting.
     */
    bool world_space_emitters_{};

    /**
     * @brief Reflect bounded, constant diffuse surfaces illuminated outside the View.
     * @details Uses world-space face normals and the scene's ambient and unshadowed punctual
     * lighting, plus the projected solid angle of one-sided rectangles. Shadow-dependent
     * punctual terms, textured faces and scene IBL depend on screen or environment samples.
     * Independent of world-space emitter tracing and diffuse GI.
     */
    bool world_space_lit_surfaces_{};
};

}  // namespace XOS::Nerion
#endif
