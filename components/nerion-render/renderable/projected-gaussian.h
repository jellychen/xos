/**
 * @file projected-gaussian.h
 * @brief Compact instance data produced when projecting Gaussian splats into a View.
 */

#ifndef NXR_RENDER_RENDERABLE_PROJECTED_GAUSSIAN_H
#define NXR_RENDER_RENDERABLE_PROJECTED_GAUSSIAN_H

#include "../core/color.h"

#include <array>

namespace XOS::Nerion {

/**
 * @brief Instanced quad data shared by the Metal, GLES and Vulkan layouts.
 */
struct ProjectedGaussian {
    /**
     * @brief Projected center in homogeneous clip coordinates.
     */
    std::array<float, 4> center_;

    /**
     * @brief Two three-sigma screen offsets packed as XY and ZW in normalized coordinates.
     */
    std::array<float, 4> axes_;

    /**
     * @brief Straight linear RGB and center opacity.
     */
    Color color_;
};

static_assert(sizeof(ProjectedGaussian) == 12 * sizeof(float));

}  // namespace XOS::Nerion
#endif
