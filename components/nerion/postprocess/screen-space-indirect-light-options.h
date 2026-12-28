/**
 * @file screen-space-indirect-light-options.h
 * @brief Controls visible and world-space diffuse light transport in a SceneView.
 */

#ifndef NXR_POSTPROCESS_SCREEN_SPACE_INDIRECT_LIGHT_OPTIONS_H
#define NXR_POSTPROCESS_SCREEN_SPACE_INDIRECT_LIGHT_OPTIONS_H

namespace XOS::Nerion {

/**
 * @brief Pass to SceneView::SetScreenSpaceIndirectLight to enable diffuse color bleeding.
 */
struct ScreenSpaceIndirectLightOptions {
    /**
     * @brief Maximum distance to incident radiance, in world units.
     */
    float max_distance_{3.0f};

    /**
     * @brief View-space thickness assigned to each visible surface, in world units.
     */
    float thickness_{0.2f};

    /**
     * @brief Linear multiplier for the gathered diffuse radiance. Zero skips the passes.
     */
    float strength_{1.0f};

    /**
     * @brief Trace at half (2) or quarter (4) of each image dimension.
     */
    unsigned downsample_{2};

    /**
     * @brief Integrate rigid emissive triangles in world space and sample visible bounce
     * separately.
     */
    bool mesh_emitters_{true};

    /**
     * @brief Blend reprojected irradiance from the previous View update, from 0 to 0.95.
     * @details Zero disables temporal integration. A value of 0.85 is suitable for diffuse
     * bounces in a moving camera. Call ResetPostProcessingHistory after an abrupt cut.
     */
    float history_weight_{};

    /**
     * @brief Prefer quarter resolution when half resolution would exceed this sample count.
     * @details Zero uses the authored downsample_ at every size. Quarter resolution is the
     * minimum supported grid, so this threshold can still be exceeded on very large targets.
     */
    unsigned half_resolution_sample_limit_{};

    /**
     * @brief Maximum number of diffuse reflections along a world-space light path, from 1 to 3.
     * @details Requires mesh_emitters_. One integrates the authored emitter at the receiver.
     * Higher values also carry light through eligible rigid, constant-color surfaces, including
     * surfaces outside the View. This work shares the existing world-space triangle budget.
     */
    unsigned world_diffuse_bounces_{1};

    /**
     * @brief Subdivide large diffuse relays when spare world-space emitter records are available.
     * @details The high-quality Scene preset enables this. Each child solves its own visibility
     * so a partially occluded wall can relay light from its exposed area.
     */
    bool refine_world_diffuse_patches_{};

    /**
     * @brief Estimate two additional diffuse returns at visible direct-light hits.
     * @details HIGH enables this for scenes without environment or ambient fill. Disable
     * it for baked lighting or when a single screen-space bounce is desired. The estimate
     * reuses the hit albedo and does not allocate another irradiance buffer.
     */
    bool screen_diffuse_multibounce_{};

    /**
     * @brief Approximate dense, uniformly emitting opaque surfaces with area samples.
     * @details Only affects the bounded world-space gather. Exact small emitters take
     * priority. Textured, deforming and over-budget meshes retain screen-space transport.
     */
    bool sample_dense_emitters_{};
};

}  // namespace XOS::Nerion
#endif
