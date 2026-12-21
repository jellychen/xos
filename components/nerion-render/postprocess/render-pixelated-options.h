/**
 * @file render-pixelated-options.h
 * @brief Configures low-resolution scene rendering with depth and normal outlines.
 */

#ifndef NXR_RENDER_POSTPROCESS_RENDER_PIXELATED_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_RENDER_PIXELATED_OPTIONS_H

namespace XOS::Nerion {

/**
 * @brief Three.js RenderPixelatedPass controls applied before a SceneView's image stack.
 */
struct RenderPixelatedOptions {
    /**
     * @brief Physical pixel divisor. One keeps the original rendering resolution.
     */
    unsigned pixel_size_{6};

    /**
     * @brief Brighten normal discontinuities by this linear multiplier. Zero disables them.
     */
    float normal_edge_strength_{0.3f};

    /**
     * @brief Darken surfaces beside falling depth. Zero disables depth outlines.
     */
    float depth_edge_strength_{0.4f};
};

}  // namespace XOS::Nerion
#endif
