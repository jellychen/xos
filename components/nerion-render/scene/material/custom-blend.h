/**
 * @file custom-blend.h
 * @brief Authored factors, equations and per-draw constants for material blending.
 */

#ifndef NXR_RENDER_SCENE_MATERIAL_CUSTOM_BLEND_H
#define NXR_RENDER_SCENE_MATERIAL_CUSTOM_BLEND_H

#include "../../core/color.h"
#include "blend-equation.h"
#include "blend-factor.h"

#include <optional>

namespace XOS::Nerion {

/**
 * @brief Configure MaterialBlendMode::CUSTOM with separate linear RGB and alpha rules.
 * @details Scene shaders supply premultiplied RGB. For source-over use ONE and
 * ONE_MINUS_SOURCE_ALPHA. Unset alpha factors and equation inherit the corresponding RGB rule.
 */
struct MaterialCustomBlend {
    /**
     * @brief Source RGB multiplier before the equation.
     */
    MaterialBlendFactor source_rgb_{MaterialBlendFactor::SOURCE_ALPHA};

    /**
     * @brief Destination RGB multiplier before the equation.
     */
    MaterialBlendFactor destination_rgb_{MaterialBlendFactor::ONE_MINUS_SOURCE_ALPHA};

    /**
     * @brief Operation used to combine the two RGB inputs.
     */
    MaterialBlendEquation rgb_equation_{MaterialBlendEquation::ADD};

    /**
     * @brief Optional source alpha multiplier. Defaults to source_rgb_.
     */
    std::optional<MaterialBlendFactor> source_alpha_;

    /**
     * @brief Optional destination alpha multiplier. Defaults to destination_rgb_.
     */
    std::optional<MaterialBlendFactor> destination_alpha_;

    /**
     * @brief Optional alpha operation. Defaults to rgb_equation_.
     */
    std::optional<MaterialBlendEquation> alpha_equation_;

    /**
     * @brief Unpremultiplied constant factors in [0, 1], defaulting to transparent black.
     */
    Color constant_{0, 0, 0, 0};
};

}  // namespace XOS::Nerion
#endif
