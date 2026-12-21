/**
 * @file capture-prefilter.h
 * @brief Metal stage bindings for captured cubemap prefiltering.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_SHADER_CAPTURE_PREFILTER_H
#define NXR_RENDER_ADAPTER_METAL_SHADER_CAPTURE_PREFILTER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Map the shared kernel onto Metal's linear fullscreen sampler.
 */
inline constexpr auto capturePrefilterMetalPrelude = R"metal(
#include <metal_stdlib>
using namespace metal;
#define NXR_RENDER_SOURCE texture2d<float> image, sampler imageSampler
#define NXR_RENDER_IMAGE image, imageSampler
#define NXR_RENDER_READ(uv) image.sample(imageSampler, (uv), metal::level(0.0f)).rgb
#define NXR_RENDER_FETCH(pixel) image.read(uint2(pixel), 0).rgb
#define NXR_RENDER_NATIVE_CAPTURE_UV(uv) (uv)
#define inversesqrt rsqrt
)metal";

/**
 * @brief Run the shared filter with native top-down output coordinates.
 */
inline constexpr auto capturePrefilterMetalMain = R"metal(
struct Raster { float4 position [[position]]; float2 uv; };
fragment float4 NxrShaderFragment(
    Raster in [[stage_in]], constant float4* params [[buffer(0)]],
    texture2d<float> image [[texture(0)]], sampler filterSampler [[sampler(0)]]) {
    return NxrFilterCapture(
        image, filterSampler, int2(in.position.xy), params[0], params[1], params[2]);
}
)metal";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_METAL_SHADER_CAPTURE_PREFILTER_H
