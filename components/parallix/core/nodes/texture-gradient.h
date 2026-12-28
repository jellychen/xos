/**
 * @file texture-gradient.h
 * @brief Preserve the linear sampling footprint for Warp coordinate and mip derivatives.
 */

#ifndef PARALLIX_CORE_NODES_TEXTURE_GRADIENT_H
#define PARALLIX_CORE_NODES_TEXTURE_GRADIENT_H

#include "../ir/value.h"

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace XOS::Parallix::Detail {

/**
 * @brief Keep a single channel of one mip footprint in graph handles, never host pixel data.
 */
struct TextureFootprint {
    /**
     * @brief Corner values in x-fastest order, including border padding.
     */
    std::array<Value, 8> corners_{};

    /**
     * @brief Fractions for the active spatial dimensions.
     */
    std::array<Value, 3> fractions_{};

    /**
     * @brief Texel scale for each coordinate, zero on a clamped edge.
     */
    std::array<Value, 3> scales_{};

    /**
     * @brief Actual filtered sample for fallback when a centered difference overflows.
     */
    Value sample_{};
};

/**
 * @brief Associate all channels of one sampler with a common pullback.
 * @param coordinates Spatial inputs in u, v, w order.
 * @param result Channels replaced by consecutive snapshots of their raw payloads.
 * @param linear True when spatial derivatives use adjacent texels.
 * @param lower Owned footprints from the base or lower mip.
 * @param upper Owned footprints from the adjacent level, empty for a single level.
 * @param fraction Clamped mip fraction, present only with upper footprints.
 * @throws std::logic_error For inconsistent footprints or invalid graph arguments.
 */
void AttachTextureGradient(
    std::span<const Value>          coordinates,
    std::span<Value>                result,
    bool                            linear,
    std::vector<TextureFootprint>&& lower,
    std::vector<TextureFootprint>&& upper    = {},
    std::optional<Value>            fraction = {});

}  // namespace XOS::Parallix::Detail

#endif
