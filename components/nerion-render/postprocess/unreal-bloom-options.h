/**
 * @file unreal-bloom-options.h
 * @brief Artist controls for the five scales of the Unreal Bloom effect.
 */

#ifndef NXR_RENDER_POSTPROCESS_UNREAL_BLOOM_OPTIONS_H
#define NXR_RENDER_POSTPROCESS_UNREAL_BLOOM_OPTIONS_H

#include "../core/vec3.h"

#include <array>

namespace XOS::Nerion {

/**
 * @brief Configure Unreal Bloom with optional per-scale linear RGB tints.
 * @see PostEffect::UnrealBloom
 */
struct UnrealBloomOptions {
    /**
     * @brief Number of progressively downsampled Gaussian levels.
     */
    static constexpr unsigned level_count_ = 5;

    /**
     * @brief Additive intensity multiplier. Zero skips the bloom pyramid.
     */
    float strength_{1};

    /**
     * @brief Blends from mostly fine halos at zero to mostly wide halos at one.
     */
    float radius_{0};

    /**
     * @brief Minimum scene-linear luminance that contributes to the halo.
     */
    float threshold_{1};

    /**
     * @brief Linear RGB multipliers from the finest half-resolution image to the coarsest.
     */
    std::array<Vec3, level_count_> tints_{
        Vec3{1, 1, 1},
        Vec3{1, 1, 1},
        Vec3{1, 1, 1},
        Vec3{1, 1, 1},
        Vec3{1, 1, 1}
    };
};

}  // namespace XOS::Nerion
#endif
