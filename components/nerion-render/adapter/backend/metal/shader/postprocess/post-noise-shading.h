/**
 * @file post-noise-shading.h
 * @brief Metal post noise shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_POSTPROCESS_POST_NOISE_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_POSTPROCESS_POST_NOISE_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Produce a unit-interval noise sample from the pixel and the frame's binary seed.
 * @details Both backends use unsigned overflow and the same high 24 bits. The caller
 * supplies bottom-up pixel coordinates and a normalized phase in [0, 1).
 */
inline constexpr char kMetalPostNoiseShading[] = R"metal(
float NxrPostNoise(uint2 pixel, float phase) {
    /*
     * Hash integer pixel coordinates and phase before converting to a float. A sine
     * multiplied by a large constant amplifies vendor rounding into unrelated grain
     * or snow, even at the same seed and pixel.
     */
    uint state = pixel.x * 0x1f123bb5u ^ pixel.y * 0x5f356495u ^ uint(phase * 16777216.0);
    state = state * 747796405u + 2891336453u;
    uint word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
    return float((word ^ (word >> 22u)) >> 8u) * (1.0 / 16777216.0);
}
)metal";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_POSTPROCESS_POST_NOISE_SHADING_H
