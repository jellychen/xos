/**
 * @file occlusion.h
 * @brief Vulkan bindings and coordinate conversion for the shared occlusion stages.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_OCCLUSION_SHADER_H
#define NXR_RENDER_ADAPTER_VULKAN_OCCLUSION_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Bind view-space normals and native depth, translating lower-left sample coordinates.
 */
inline constexpr auto vulkanOcclusionHeader = R"glsl(#version 450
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
layout(set=0,binding=0) uniform sampler2D sourceImage;
layout(set=0,binding=1) uniform sampler2D depthImage;
layout(set=0,binding=2) uniform sampler2D normalImage;
layout(set=0,binding=3) uniform sampler2D selectionImage;
layout(push_constant) uniform OcclusionControls { vec4 parameters[8]; };
layout(location=0) out vec4 outputColor;

float NxrOcclusionReadDepth(ivec2 pixel, ivec2 extent) {
    return texelFetch(depthImage, ivec2(pixel.x, extent.y - 1 - pixel.y), 0).r;
}

vec4 NxrOcclusionReadColor(ivec2 pixel, ivec2 extent) {
    return texelFetch(sourceImage, ivec2(pixel.x, extent.y - 1 - pixel.y), 0);
}

float NxrOcclusionSampleColor(vec2 uv) {
    return textureLod(sourceImage, vec2(uv.x, 1.0 - uv.y), 0.0).r;
}

vec3 NxrOcclusionReadNormal(ivec2 pixel, ivec2 extent) {
    return texelFetch(normalImage, ivec2(pixel.x, extent.y - 1 - pixel.y), 0).rgb * 2.0 - 1.0;
}

bool NxrSsrReceives(ivec2 pixel, ivec2 extent) {
    return texelFetch(selectionImage, ivec2(pixel.x, extent.y - 1 - pixel.y), 0).r > 0.0;
}
)glsl";

/**
 * @brief Read a native pixel and evaluate the selected occlusion stage.
 */
inline constexpr auto vulkanOcclusionEntry = R"glsl(
void main() {
    ivec2 extent = textureSize(depthImage, 0);
    float height = parameters[1].w == 7.0 ? parameters[3].y : float(extent.y);
    vec2 rasterPoint = vec2(gl_FragCoord.x, height - gl_FragCoord.y);
    outputColor = NxrGeometryPost(rasterPoint, extent, parameters[0], parameters[1], parameters[2],
        parameters[3], parameters[4], parameters[5], parameters[6], parameters[7]);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
