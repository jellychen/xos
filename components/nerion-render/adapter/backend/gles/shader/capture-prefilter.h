/**
 * @file capture-prefilter.h
 * @brief GLSL stage bindings for captured cubemap prefiltering.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_SHADER_CAPTURE_PREFILTER_H
#define NXR_RENDER_ADAPTER_GLES_SHADER_CAPTURE_PREFILTER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Bind the raw capture or its linear pyramid in the fullscreen shader ABI.
 */
inline constexpr auto capturePrefilterGlslPrelude = R"glsl(#version 300 es
precision highp float;
precision highp int;
in vec2 texcoord;
out vec4 outputColor;
uniform highp sampler2D tDiffuse;
uniform vec4 nxrParams[8];
// Ordinary GLES targets are bottom-up. Write the new atlas in uploaded texture row order.
#define NXR_RENDER_NATIVE_CAPTURE_UV(uv) vec2((uv).x, 1.0 - (uv).y)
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
inline constexpr auto capturePrefilterGlslMain = R"glsl(
void main() {
    outputColor = NxrFilterCapture(tDiffuse, int2(gl_FragCoord.xy), nxrParams[0],
                                  nxrParams[1], nxrParams[2]);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_GLES_SHADER_CAPTURE_PREFILTER_H
