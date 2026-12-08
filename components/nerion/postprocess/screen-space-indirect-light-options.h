/**
 * @file screen-space-indirect-light-options.h
 * @brief Controls one visible diffuse light bounce in a SceneView.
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
};

}  // namespace XOS::Nerion
#endif
