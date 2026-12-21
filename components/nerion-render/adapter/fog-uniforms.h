/**
 * @file fog-uniforms.h
 * @brief Per-View fog color, attenuation, and depth reconstruction.
 */

#ifndef NXR_RENDER_ADAPTER_FOG_UNIFORMS_H
#define NXR_RENDER_ADAPTER_FOG_UNIFORMS_H

#include "../postprocess/tone-mapping.h"

#include <glm/vec4.hpp>

namespace XOS::Nerion::Detail {

/**
 * @brief Common float4 order read by the scene fragment shaders.
 */
struct alignas(16) FogUniforms {
    /**
     * @brief Linear RGB and the model in W (zero disabled, one range, two exponential).
     * @details RGB uses display encoding when range_.w requests a display resolve.
     * A fog-free display resolve uses minus one for Neutral or minus two for ACES filmic.
     */
    glm::vec4 color_{};

    /**
     * @brief Near, far, exponential density, and orthographic viewport height or zero.
     * @details A negative W also requests sRGB raster output. The height is then -W - 1.
     */
    glm::vec4 range_{};

    /**
     * @brief Orthographic view depth as a function of top-down pixel XY, raster Z and one.
     * @details When color_.w is negative, X holds the forward curve exposure.
     */
    glm::vec4 depth_{};

    /**
     * @brief Request display encoding in this View without expanding the shared GPU block.
     * @param curve NONE, NEUTRAL or ACES_FILMIC as validated by the frame planner.
     * @param exposure Multiplier for the selected curve. NONE ignores the value.
     */
    void EncodeBeforeResolve(ToneMapping curve, float exposure) noexcept {
        range_.w = -1.0f - range_.w;
        if (curve != ToneMapping::NONE) {
            color_.w = curve == ToneMapping::NEUTRAL ? -1.0f : -2.0f;
            depth_.x = exposure;
        }
    }
};

static_assert(sizeof(FogUniforms) == 48);

}  // namespace XOS::Nerion::Detail
#endif
