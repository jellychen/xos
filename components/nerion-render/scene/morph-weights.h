/**
 * @file morph-weights.h
 * @brief Independently animated morph weights for an instance of a shared geometry.
 */

#ifndef NXR_RENDER_SCENE_MORPH_WEIGHTS_H
#define NXR_RENDER_SCENE_MORPH_WEIGHTS_H

#include "morph-channel.h"

#include <span>
#include <vector>

namespace XOS::Nerion {

/**
 * @brief Own the weights for one mesh instance or for the primitives of one glTF node.
 */
class MorphWeights final {
public:

    /**
     * @brief Maximum target count supported by the common GPU vertex path.
     */
    static constexpr std::size_t capacity_ = 128;

    /**
     * @brief Start with zero influence for each target.
     */
    explicit MorphWeights(std::size_t count);

    /**
     * @brief Start with zero influence and optional progressive morph controls.
     * @param count Number of geometry targets.
     * @param channels Non-overlapping channels in target order.
     */
    MorphWeights(std::size_t count, std::vector<MorphChannel>&& channels);

    /**
     * @brief Set a single finite relative influence. Negative weights extrapolate.
     */
    void Set(std::size_t index, float value);

    /**
     * @brief Replace all weights atomically after validating the span.
     */
    void Set(std::span<const float> values);

    /**
     * @brief Borrow application weights in target order before progressive interpolation.
     */
    [[nodiscard]] std::span<const float> Values() const noexcept {
        return values_;
    }

    /**
     * @brief Borrow the resolved relative coefficients used to deform geometry.
     */
    [[nodiscard]] std::span<const float> ResolvedValues() const noexcept {
        return channels_.empty() ? values_ : resolved_;
    }

private:

    /**
     * @brief Resolve each channel against its neutral pose and neighboring authored shapes.
     */
    void Resolve() noexcept;

    /**
     * @brief Fixed-size array for the targets controlled by an instance.
     */
    std::vector<float> values_;

    /**
     * @brief Optional ordered definitions for progressive channels in a model instance.
     */
    std::vector<MorphChannel> channels_;

    /**
     * @brief Interpolated coefficients for instances with progressive channels.
     */
    std::vector<float> resolved_;
};

}  // namespace XOS::Nerion
#endif
