/**
 * @file gaussian-splat.h
 * @brief One Gaussian center, orientation, scale and base appearance.
 */

#ifndef NXR_RENDER_RENDERABLE_GAUSSIAN_SPLAT_H
#define NXR_RENDER_RENDERABLE_GAUSSIAN_SPLAT_H

#include "../core/color.h"
#include "../core/vec3.h"

#include <array>

namespace XOS::Nerion {

/**
 * @brief Author a Gaussian in object space before constructing a GaussianSplats node.
 */
struct GaussianSplat {
    /**
     * @brief Object-space center.
     */
    Vec3 position_{};

    /**
     * @brief Positive standard deviations on the three local axes, in object-space units.
     */
    Vec3 scale_{1, 1, 1};

    /**
     * @brief Quaternion in scalar-first order. The node normalizes it once.
     */
    std::array<float, 4> rotation_{1, 0, 0, 0};

    /**
     * @brief Straight base RGB in the node's input color space, and opacity in [0, 1].
     */
    Color color_{1, 1, 1, 1};
};

}  // namespace XOS::Nerion
#endif
