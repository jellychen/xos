/**
 * @file blend-factor.h
 * @brief Fixed-function scale factors for material color and coverage.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_BLEND_FACTOR_H
#define NXR_RENDER_SCENE_MATERIAL_BLEND_FACTOR_H

namespace XOS::Nerion {

/**
 * @brief Scale one contribution before applying the material's blend equation.
 */
enum class MaterialBlendFactor {
    /**
     * @brief Discard the contribution.
     */
    ZERO,
    /**
     * @brief Keep the entire contribution.
     */
    ONE,
    /**
     * @brief Scale by one minus the incoming fragment alpha.
     */
    ONE_MINUS_SOURCE_ALPHA,
    /**
     * @brief Scale by one minus the incoming fragment color, component by component.
     */
    ONE_MINUS_SOURCE_COLOR,
    /**
     * @brief Scale by the stored framebuffer color, component by component.
     */
    DESTINATION_COLOR,
    /**
     * @brief Scale by the incoming fragment color, component by component.
     */
    SOURCE_COLOR,
    /**
     * @brief Scale by the incoming fragment alpha.
     */
    SOURCE_ALPHA,
    /**
     * @brief Scale by the stored framebuffer alpha.
     */
    DESTINATION_ALPHA,
    /**
     * @brief Scale by one minus the stored framebuffer alpha.
     */
    ONE_MINUS_DESTINATION_ALPHA,
    /**
     * @brief Scale by one minus the stored framebuffer color.
     */
    ONE_MINUS_DESTINATION_COLOR,
    /**
     * @brief Scale RGB by min(source alpha, one minus destination alpha), with alpha unchanged.
     */
    SOURCE_ALPHA_SATURATE,
    /**
     * @brief Scale by the material's constant RGB, or its constant alpha for alpha blending.
     */
    CONSTANT_COLOR,
    /**
     * @brief Scale by one minus the material's constant color.
     */
    ONE_MINUS_CONSTANT_COLOR,
    /**
     * @brief Scale by the material's constant alpha.
     */
    CONSTANT_ALPHA,
    /**
     * @brief Scale by one minus the material's constant alpha.
     */
    ONE_MINUS_CONSTANT_ALPHA,
};

}  // namespace XOS::Nerion
#endif
