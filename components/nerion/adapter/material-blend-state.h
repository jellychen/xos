/**
 * @file material-blend-state.h
 * @brief Shared factor selection for the native material blend state.
 */

#ifndef NXR_ADAPTER_MATERIAL_BLEND_STATE_H
#define NXR_ADAPTER_MATERIAL_BLEND_STATE_H

#include "../scene/material/blend-mode.h"

#include <array>
#include <cstddef>

namespace XOS::Nerion::Detail {

/**
 * @brief Factors used by the premultiplied blend modes.
 */
enum class MaterialBlendFactor : std::size_t {
    ZERO,
    ONE,
    ONE_MINUS_SOURCE_ALPHA,
    ONE_MINUS_SOURCE_COLOR,
    DESTINATION_COLOR,
};

/**
 * @brief RGB and alpha factors for additive fixed-function equations.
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
};

/**
 * @brief Number of modes in a format-local native pipeline cache.
 */
inline constexpr unsigned kMaterialBlendModes = unsigned(MaterialBlendMode::MULTIPLY) + 1;

/**
 * @brief Resolve a premultiplied material mode to factors shared by all backends.
 * @param mode Material mode after the draw's coverage policy has been resolved.
 * @return Factors ordered by RGB first, then alpha. NONE disables blending at the caller.
 */
constexpr MaterialBlendState MaterialBlendFactors(MaterialBlendMode mode) noexcept {
    using enum MaterialBlendFactor;
    constexpr std::array<MaterialBlendState, kMaterialBlendModes> kFactors{{
        {ONE, ZERO, ONE, ZERO},
        {ONE, ONE_MINUS_SOURCE_ALPHA, ONE, ONE_MINUS_SOURCE_ALPHA},
        {ONE, ONE, ONE, ONE},
        {ZERO, ONE_MINUS_SOURCE_COLOR, ZERO, ONE},
        {DESTINATION_COLOR, ONE_MINUS_SOURCE_ALPHA, ZERO, ONE},
    }};
    return kFactors[static_cast<std::size_t>(mode)];
}

}  // namespace XOS::Nerion::Detail
#endif
