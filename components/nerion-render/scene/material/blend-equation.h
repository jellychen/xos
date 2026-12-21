/**
 * @file blend-equation.h
 * @brief Hardware composition operations for material blending.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_BLEND_EQUATION_H
#define NXR_RENDER_SCENE_MATERIAL_BLEND_EQUATION_H

namespace XOS::Nerion {

/**
 * @brief Combine the source fragment and framebuffer destination independently per channel.
 */
enum class MaterialBlendEquation {
    /**
     * @brief Add the scaled source and destination.
     */
    ADD,
    /**
     * @brief Subtract the scaled destination from the scaled source.
     */
    SUBTRACT,
    /**
     * @brief Subtract the scaled source from the scaled destination.
     */
    REVERSE_SUBTRACT,
    /**
     * @brief Take the smaller unscaled input and ignore blend factors.
     */
    MIN,
    /**
     * @brief Take the larger unscaled input and ignore blend factors.
     */
    MAX,
};

}  // namespace XOS::Nerion
#endif
