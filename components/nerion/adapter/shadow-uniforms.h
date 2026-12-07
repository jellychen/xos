/**
 * @file shadow-uniforms.h
 * @brief Shader data for a scene view's depth atlas.
 */

#ifndef NXR_ADAPTER_SHADOW_UNIFORMS_H
#define NXR_ADAPTER_SHADOW_UNIFORMS_H

#include "../core/matrix.h"
#include "scene-lighting.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Pack shadow data in the same layout as the GLES and Metal constant blocks.
 */
struct alignas(16) ShadowUniforms {
    /**
     * @brief Allocate up to this many map faces across the lights in one scene view.
     */
    static constexpr unsigned capacity_ = 24;

    /**
     * @brief Number of tiles per atlas row, reciprocal atlas width and height, tile size.
     */
    glm::vec4 atlas_{};

    /**
     * @brief Color target height in X for consistently seeding the filter in screen space.
     */
    glm::vec4 raster_{};

    /**
     * @brief Signed one-based first face, depth bias, world-space normal bias and filter radius.
     */
    std::array<glm::vec4, SceneLighting::capacity_> lights_{};

    /**
     * @brief Shadow attenuation strengths, packed four faces per float4.
     */
    std::array<glm::vec4, capacity_ / 4> strengths_{};

    /**
     * @brief Per-face penumbra scale in texels per unit of normalized blocker separation.
     */
    std::array<glm::vec4, capacity_ / 4> penumbra_{};

    /**
     * @brief Zero-to-one clip-space shadow transforms arranged in atlas tile order.
     */
    std::array<Matrix, capacity_> transforms_{};
};

static_assert(
    sizeof(ShadowUniforms) ==
    (2 + SceneLighting::capacity_ + ShadowUniforms::capacity_ / 2 + ShadowUniforms::capacity_ * 4) *
        16);

}  // namespace XOS::Nerion::Detail
#endif
