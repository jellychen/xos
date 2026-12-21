/**
 * @file blend-mode.h
 * @brief Fixed-function color blending for premultiplied material output.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_BLEND_MODE_H
#define NXR_RENDER_SCENE_MATERIAL_BLEND_MODE_H

namespace XOS::Nerion {

/**
 * @brief Select the material's compositing operation on the scene color attachment.
 */
enum class MaterialBlendMode {
    /**
     * @brief Replace destination color and alpha with the fragment output.
     */
    NONE,
    /**
     * @brief Use source-over whenever the material has translucent coverage.
     */
    NORMAL,
    /**
     * @brief Add source color and coverage to the accumulated destination.
     */
    ADDITIVE,
    /**
     * @brief Attenuate destination RGB by one minus source RGB, preserving destination alpha.
     */
    SUBTRACTIVE,
    /**
     * @brief Multiply destination RGB by the source color through its coverage.
     */
    MULTIPLY,
    /**
     * @brief Apply the factors and equations in the material's custom_blend_ settings.
     */
    CUSTOM,
};

}  // namespace XOS::Nerion
#endif
