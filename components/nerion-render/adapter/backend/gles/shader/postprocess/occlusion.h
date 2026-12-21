/**
 * @file occlusion.h
 * @brief GLES shader entry point for the occlusion gather and filter.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_OCCLUSION_SHADER_H
#define NXR_RENDER_ADAPTER_GLES_OCCLUSION_SHADER_H

#include "gtao-shader.h"
#include "sao-shader.h"
#include "ssao-shader.h"
#include "ssr-shader.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Assemble the occlusion gather with native GLES lower-left texel coordinates.
 * @return GLSL ES 3 shader text, ready to link with the fullscreen vertex stage.
 */
[[nodiscard]] inline std::string GlesOcclusionSource() {
    return std::string(R"glsl(#version 300 es
precision highp float;
precision highp int;
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define int2 ivec2
#define NXR_RENDER_SSAO_DIRECTIONS_BEGIN const vec3 nxrSsaoDirections[64] = vec3[64](
#define NXR_RENDER_SSAO_DIRECTIONS_END );
#define NXR_RENDER_GTAO_NOISE_BEGIN const uint nxrGtaoNoise[25] = uint[25](
#define NXR_RENDER_GTAO_NOISE_END );
#define NXR_RENDER_OCCLUSION_DEPTH_PARAMETER
#define NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT
#define NXR_RENDER_OCCLUSION_COLOR_ARGUMENT
#define NXR_RENDER_OCCLUSION_NORMAL_ARGUMENT
#define NXR_RENDER_SSR_MASK_ARGUMENT
#define NXR_RENDER_OCCLUSION_INPUT_PARAMETER
#define NXR_RENDER_OCCLUSION_INPUT_ARGUMENT
uniform highp sampler2D sourceImage;
uniform highp sampler2D depthImage;
uniform highp sampler2D normalImage;
uniform highp sampler2D selectionImage;
uniform vec4 parameters[8];
uniform bool externalGuide;
out vec4 outputColor;

ivec2 NxrGuideTexel(ivec2 pixel, ivec2 extent) {
    return externalGuide ? ivec2(pixel.x, extent.y - 1 - pixel.y) : pixel;
}

float NxrOcclusionReadDepth(ivec2 pixel, ivec2 extent) {
    return texelFetch(depthImage, NxrGuideTexel(pixel, extent), 0).r;
}

vec4 NxrOcclusionReadColor(ivec2 pixel, ivec2 extent) {
    return texelFetch(sourceImage, pixel, 0);
}

float NxrOcclusionSampleColor(vec2 uv) {
    return textureLod(sourceImage, uv, 0.0).r;
}

vec3 NxrOcclusionReadNormal(ivec2 pixel, ivec2 extent) {
    return texelFetch(normalImage, NxrGuideTexel(pixel, extent), 0).rgb * 2.0 - 1.0;
}

bool NxrSsrReceives(ivec2 pixel, ivec2 extent) {
    return texelFetch(selectionImage, pixel, 0).r > 0.0;
}
)glsl")
        .append(kGlesSsaoShaderCore)
        .append(kGlesSaoShaderCore)
        .append(kGlesGtaoShaderCore)
        .append(kGlesSsrShaderCore)
        .append(R"glsl(
void main() {
    outputColor = NxrGeometryPost(gl_FragCoord.xy, textureSize(depthImage, 0), parameters[0], parameters[1],
        parameters[2], parameters[3], parameters[4], parameters[5], parameters[6], parameters[7]);
}
)glsl");
}

}  // namespace XOS::Nerion::Detail
#endif
