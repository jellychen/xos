/**
 * @file material-blend-state.h
 * @brief Shared factor selection for the native material blend state.
 */

#ifndef NXR_RENDER_ADAPTER_MATERIAL_BLEND_STATE_H
#define NXR_RENDER_ADAPTER_MATERIAL_BLEND_STATE_H

#include "../scene/material/blend-mode.h"
#include "../scene/material/custom-blend.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace XOS::Nerion::Detail {

/**
 * @brief Number of factors in the native API translation tables.
 */
inline constexpr unsigned kMaterialBlendFactors =
    unsigned(MaterialBlendFactor::ONE_MINUS_CONSTANT_ALPHA) + 1;

/**
 * @brief Number of equations in the native API translation tables.
 */
inline constexpr unsigned kMaterialBlendEquations = unsigned(MaterialBlendEquation::MAX) + 1;

/**
 * @brief Resolved pipeline state. The dynamic RGBA constant is stored separately.
 */
struct MaterialBlendState {
    /**
     * @brief Multipliers applied to source and destination RGB contributions.
     */
    MaterialBlendFactor source_rgb_;
    MaterialBlendFactor destination_rgb_;
    /**
     * @brief Multipliers applied to source and destination coverage.
     */
    MaterialBlendFactor source_alpha_;
    MaterialBlendFactor destination_alpha_;

    /**
     * @brief Independent RGB and alpha blend equations.
     */
    MaterialBlendEquation rgb_equation_{MaterialBlendEquation::ADD};
    MaterialBlendEquation alpha_equation_{MaterialBlendEquation::ADD};

    /**
     * @brief Pack the fixed-function state without including the per-draw constant.
     * @return Unique key for legal factor and equation values.
     */
    [[nodiscard]] constexpr std::uint32_t Key() const noexcept {
        static_assert(kMaterialBlendFactors <= 16 && kMaterialBlendEquations <= 8);
        return unsigned(source_rgb_) | (unsigned(destination_rgb_) << 4) |
               (unsigned(source_alpha_) << 8) | (unsigned(destination_alpha_) << 12) |
               (unsigned(rgb_equation_) << 16) | (unsigned(alpha_equation_) << 19);
    }
};

/**
 * @brief Number of modes in a format-local native pipeline cache.
 */
inline constexpr unsigned kMaterialBlendModes = unsigned(MaterialBlendMode::CUSTOM) + 1;

/**
 * @brief Reduce an RGB-style factor to the scalar value used for alpha blending.
 * @param factor Incoming factor, possibly inherited from the RGB slot.
 * @return Equivalent alpha factor across the three native APIs.
 */
[[nodiscard]] constexpr MaterialBlendFactor AlphaBlendFactor(MaterialBlendFactor factor) noexcept {
    using enum MaterialBlendFactor;
    switch (factor) {
    case SOURCE_COLOR:                return SOURCE_ALPHA;
    case ONE_MINUS_SOURCE_COLOR:      return ONE_MINUS_SOURCE_ALPHA;
    case DESTINATION_COLOR:           return DESTINATION_ALPHA;
    case ONE_MINUS_DESTINATION_COLOR: return ONE_MINUS_DESTINATION_ALPHA;
    case CONSTANT_COLOR:              return CONSTANT_ALPHA;
    case ONE_MINUS_CONSTANT_COLOR:    return ONE_MINUS_CONSTANT_ALPHA;
    case SOURCE_ALPHA_SATURATE:       return ONE;
    default:                          return factor;
    }
}

/**
 * @brief Resolve a premultiplied material mode to factors shared by all backends.
 * @param mode Material mode after the draw's coverage policy has been resolved.
 * @param settings Borrowed custom rules, used only in CUSTOM mode. Null uses defaults.
 * @return Resolved factors and equations. NONE disables blending at the caller.
 */
constexpr MaterialBlendState MaterialBlendFactors(
    MaterialBlendMode          mode,
    const MaterialCustomBlend* settings = nullptr) noexcept {
    using enum MaterialBlendFactor;
    constexpr std::array<MaterialBlendState, unsigned(MaterialBlendMode::CUSTOM)> kFactors{
        {
         {ONE, ZERO, ONE, ZERO},
         {ONE, ONE_MINUS_SOURCE_ALPHA, ONE, ONE_MINUS_SOURCE_ALPHA},
         {ONE, ONE, ONE, ONE},
         {ZERO, ONE_MINUS_SOURCE_COLOR, ZERO, ONE},
         {DESTINATION_COLOR, ONE_MINUS_SOURCE_ALPHA, ZERO, ONE},
         }
    };
    if (mode != MaterialBlendMode::CUSTOM) {
        return kFactors[static_cast<std::size_t>(mode)];
    }

    constexpr MaterialCustomBlend kDefault;
    const auto&                   authored = settings ? *settings : kDefault;
    const auto                    alpha = authored.alpha_equation_.value_or(authored.rgb_equation_);
    const bool                    rgbMinMax = authored.rgb_equation_ >= MaterialBlendEquation::MIN;
    const bool                    alphaMinMax = alpha >= MaterialBlendEquation::MIN;
    // MIN and MAX ignore their factors. Canonicalizing them allows reuse of the same PSO.
    return {
        rgbMinMax ? ONE : authored.source_rgb_,
        rgbMinMax ? ONE : authored.destination_rgb_,
        alphaMinMax ? ONE : AlphaBlendFactor(authored.source_alpha_.value_or(authored.source_rgb_)),
        alphaMinMax
            ? ONE
            : AlphaBlendFactor(authored.destination_alpha_.value_or(authored.destination_rgb_)),
        authored.rgb_equation_,
        alpha};
}

/**
 * @brief Clamp the blend constant to normalized RGBA before binding it.
 * @param constant Authored linear color and independent alpha components.
 * @return Unpremultiplied values suitable for dynamic native state.
 */
[[nodiscard]] inline std::array<float, 4> MaterialBlendConstant(const Color& constant) noexcept {
    const auto clamp = [](float value) {
        return std::isnan(value) ? 0.0f : std::clamp(value, 0.0f, 1.0f);
    };
    return {clamp(constant.r_), clamp(constant.g_), clamp(constant.b_), clamp(constant.a_)};
}

}  // namespace XOS::Nerion::Detail
#endif
