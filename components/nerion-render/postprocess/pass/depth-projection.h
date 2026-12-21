/**
 * @file depth-projection.h
 * @brief Camera parameters for interpreting a retained SceneView depth image.
 */

#ifndef NXR_RENDER_POSTPROCESS_DEPTH_PROJECTION_H
#define NXR_RENDER_POSTPROCESS_DEPTH_PROJECTION_H

namespace XOS::Nerion::Detail {

/**
 * @brief Projection snapshot captured alongside the pixels that it describes.
 */
struct DepthProjection {
    /**
     * @brief Near clip distance in scene units.
     */
    float near_plane_;

    /**
     * @brief Far clip distance in scene units.
     */
    float far_plane_;

    /**
     * @brief Selects linear depth for an orthographic camera.
     */
    bool orthographic_;
};

}  // namespace XOS::Nerion::Detail
#endif
