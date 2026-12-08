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
     * @details RGB uses display encoding when range_.w requests a display resolve.
     */
    glm::vec4 color_{};

    /**
     * @brief Near, far, exponential density, and orthographic viewport height or zero.
     * @details A negative W also requests sRGB raster output. The height is then -W - 1.
     */
    glm::vec4 range_{};

    /**
     * @brief Orthographic view depth as a function of top-down pixel XY, raster Z and one.
     */
    glm::vec4 depth_{};

    /**
     * @brief Request display encoding in this View without expanding the shared GPU block.
     */
    void EncodeBeforeResolve() noexcept {
        range_.w = -1.0f - range_.w;
    }
};

static_assert(sizeof(FogUniforms) == 48);

}  // namespace XOS::Nerion::Detail
#endif
