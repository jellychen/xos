/**
 * @file capture-prefilter.h
 * @brief Vulkan GLSL stage bindings for captured cubemap prefiltering.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SHADER_CAPTURE_PREFILTER_H
#define NXR_RENDER_ADAPTER_VULKAN_SHADER_CAPTURE_PREFILTER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Bind the raw capture or its linear pyramid in the fullscreen shader ABI.
 */
inline constexpr auto capturePrefilterVulkanPrelude = R"glsl(#version 450
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;
layout(set=0, binding=0) uniform sampler2D tDiffuse;
layout(push_constant) uniform Controls { vec4 nxrParams[8]; };
#define NXR_RENDER_NATIVE_CAPTURE_UV(uv) (uv)
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define int2 ivec2
#define NXR_RENDER_SOURCE sampler2D image
#define NXR_RENDER_IMAGE image
#define NXR_RENDER_READ(uv) textureLod(image, (uv), 0.0).rgb
#define NXR_RENDER_FETCH(pixel) texelFetch(image, (pixel), 0).rgb
)glsl";

/**
 * @brief Run one pyramid or convolution pass for each output texel.
 */
inline constexpr auto capturePrefilterVulkanMain = R"glsl(
void main() {
    outputColor = NxrFilterCapture(tDiffuse, int2(gl_FragCoord.xy), nxrParams[0],
                                  nxrParams[1], nxrParams[2]);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_VULKAN_SHADER_CAPTURE_PREFILTER_H
