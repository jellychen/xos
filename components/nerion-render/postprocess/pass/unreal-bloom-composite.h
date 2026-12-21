/**
 * @file unreal-bloom-composite.h
 * @brief Weighted five-input resolve of the Unreal Bloom mip pyramid.
 */

#ifndef NXR_RENDER_POSTPROCESS_UNREAL_BLOOM_COMPOSITE_H
#define NXR_RENDER_POSTPROCESS_UNREAL_BLOOM_COMPOSITE_H

#include "../unreal-bloom-options.h"

#include <array>

namespace XOS::Nerion::Detail {

/**
 * @brief Combine the horizontal and vertical blur results into one half-resolution halo.
 */
struct UnrealBloomCompositePass {
    /**
     * @brief Blurred image indices in ascending order of blur scale.
     */
    std::array<unsigned, UnrealBloomOptions::level_count_> levels_;

    /**
     * @brief Halo attachment receiving the weighted RGB and derived alpha.
     */
    unsigned target_;

    /**
     * @brief Five GPU-aligned float4 values containing weighted linear RGB multipliers.
     */
    std::array<float, UnrealBloomOptions::level_count_ * 4> gains_;
};

}  // namespace XOS::Nerion::Detail
#endif
