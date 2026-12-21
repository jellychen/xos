/**
 * @file morph-blend-slot.h
 * @brief One scalar accumulation slot for a mesh's Morph controls.
 */

#ifndef NXR_RENDER_ANIMATION_MORPH_BLEND_SLOT_H
#define NXR_RENDER_ANIMATION_MORPH_BLEND_SLOT_H

#include <cstddef>
#include <optional>

namespace XOS::Nerion::Detail {

/**
 * @brief Protect an authored influence while one or more actions animate its target.
 */
struct MorphBlendSlot {
    /**
     * @brief Original application influence captured before the first track binds.
     */
    std::optional<float> original_;
    /**
     * @brief Normalized weighted result from the current sample.
     */
    float value_{};
    /**
     * @brief Sum of contributing action weights for this sample.
     */
    double weight_{};
    /**
     * @brief Weighted offsets applied after the absolute influence has been evaluated.
     */
    double additive_{};
    /**
     * @brief Number of tracks that still own this target.
     */
    std::size_t users_{};
};

}  // namespace XOS::Nerion::Detail
#endif
