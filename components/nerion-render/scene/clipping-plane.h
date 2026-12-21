/**
 * @file clipping-plane.h
 * @brief World-space half-space used to clip a Scene's camera draws.
 */

#ifndef NXR_RENDER_SCENE_CLIPPING_PLANE_H
#define NXR_RENDER_SCENE_CLIPPING_PLANE_H

#include "../core/vec3.h"

#include <cstddef>
#include <span>

namespace XOS::Nerion {

/**
 * @brief Capacity of a View's scene-wide clipping uniform block.
 */
inline constexpr std::size_t kSceneClippingPlaneLimit = 8;

/**
 * @brief Keep points whose world position satisfies dot(normal_, position) + constant_ >= 0.
 * @details For example, {{1, 0, 0}, -2} keeps the half-space X >= 2.
 */
struct ClippingPlane final {
    /**
     * @brief Nonzero inward normal. Scaling it and constant_ together preserves the half-space.
     */
    Vec3 normal_{1, 0, 0};

    /**
     * @brief Constant in the same scale as the normal.
     */
    float constant_{};
};

namespace Detail {

/**
 * @brief Validate equations before publishing a new global or material plane list.
 * @param planes Authored inward half-spaces, including an empty list to clear clipping.
 * @throws std::invalid_argument For invalid equations or more than eight planes.
 */
void ValidateClippingPlanes(std::span<const ClippingPlane> planes);

}  // namespace Detail

}  // namespace XOS::Nerion
#endif
