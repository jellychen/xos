/**
 * @file depth-preview-pass.h
 * @brief Consume a scene's sampleable opaque depth attachment in a fullscreen pass.
 */

#ifndef NXR_RENDER_ADAPTER_DEPTH_PREVIEW_PASS_H
#define NXR_RENDER_ADAPTER_DEPTH_PREVIEW_PASS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve device depth to linear camera distance for diagnostics and regression tests.
 */
struct DepthPreviewPass {
    /**
     * @brief Retained SceneView attachment index, containing both depth and color.
     */
    unsigned target_;

    /**
     * @brief Near camera plane in world units.
     */
    float near_plane_;

    /**
     * @brief Far camera plane in world units.
     */
    float far_plane_;

    /**
     * @brief Selects linear device depth for an orthographic View.
     */
    bool orthographic_;
};

}  // namespace XOS::Nerion::Detail
#endif
