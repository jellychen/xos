/**
 * @file morph-blend.h
 * @brief Blend each Morph control independently and publish one pose per node.
 */

#ifndef NXR_RENDER_ANIMATION_MORPH_BLEND_H
#define NXR_RENDER_ANIMATION_MORPH_BLEND_H

#include "morph-blend-slot.h"
#include "../scene/morph-weights.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Hold the mixer state for either full or sparse tracks addressing one MorphWeights.
 */
struct MorphBlend {
    /**
     * @brief Accumulator slots in the geometry's target order.
     */
    std::vector<MorphBlendSlot> slots_;

    /**
     * @brief Retain an independently captured original value for each keyed control.
     * @param weights Borrowed application weights before progressive shape mapping.
     * @param indices Keyed target indices. An empty span selects every control.
     */
    void Claim(std::span<const float> weights, std::span<const std::size_t> indices);

    /**
     * @brief Stop retaining the authoring values for the controls driven by one track.
     * @param indices Keyed target indices, or empty for all controls.
     */
    void Release(std::span<const std::size_t> indices) noexcept;

    /**
     * @brief Add a full or sparse sampled influence vector without touching scene state.
     * @param sample Interpolated raw Morph weights in track order.
     * @param indices Keyed target indices, or empty for an ordered full track.
     * @param weight Positive action weight.
     * @param additive True when the sampled influences are signed offsets.
     */
    void Add(
        std::span<const float>       sample,
        std::span<const std::size_t> indices,
        double                       weight,
        bool                         additive);

    /**
     * @brief Apply mixed influences and restore controls no longer owned by an action.
     * @param weights Destination state shared by the node's imported drawables.
     * @return True while any controls remain bound.
     */
    bool Commit(MorphWeights& weights);
};

}  // namespace XOS::Nerion::Detail
#endif
