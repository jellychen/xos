/**
 * @file fog-uniforms.h
 * @brief Per-View fog color, attenuation, and depth reconstruction.
 */

#ifndef NXR_ADAPTER_FOG_UNIFORMS_H
#define NXR_ADAPTER_FOG_UNIFORMS_H

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Common float4 order read by the scene fragment shaders.
 */
struct alignas(16) FogUniforms {
    /**
     * @brief Linear RGB and the model in W (zero disabled, one range, two exponential).
     */
    glm::vec4 color_{};

    /**
     * @brief Near, far, exponential density, and orthographic viewport height or zero.
     */
    glm::vec4 range_{};

    /**
     * @brief Orthographic view depth as a function of top-down pixel XY, raster Z and one.
     */
    glm::vec4 depth_{};
};

static_assert(sizeof(FogUniforms) == 48);

}  // namespace XOS::Nerion::Detail
#endif
