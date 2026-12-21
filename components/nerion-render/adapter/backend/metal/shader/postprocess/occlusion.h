/**
 * @file occlusion.h
 * @brief Metal bindings and coordinate conversion for the occlusion stages.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_OCCLUSION_SHADER_H
#define NXR_RENDER_ADAPTER_METAL_OCCLUSION_SHADER_H

#include "gtao-shader.h"
#include "sao-shader.h"
#include "ssao-shader.h"
#include "ssr-shader.h"

#include <string>

namespace XOS::Nerion::Detail {

/**
 * @brief Assemble the occlusion stages with Metal's top-down attachment coordinates.
 * @param external Use linear color textures for imported device depth.
 * @return Metal source text appended to the renderer's native shader library.
 */
[[nodiscard]] inline std::string MetalOcclusionSource(bool external = false) {
    /*
     * Metal validates depth and color texture types at pipeline creation. Compile
     * the same kernels in separate namespaces so neither path needs a dummy texture.
     */
    std::string source = external ? R"msl(
#define NXR_RENDER_GUIDE_NAMESPACE NxrExternalGuide
namespace NxrExternalGuide {
using GuideDepth = texture2d<float>;
#define NXR_RENDER_GUIDE_FRAGMENT ExternalOcclusionFragment
#define NXR_RENDER_GUIDE_READ(position) depthImage.read(position).r
)msl"
                                  : R"msl(
#define NXR_RENDER_GUIDE_NAMESPACE NxrInternalGuide
namespace NxrInternalGuide {
using GuideDepth = depth2d<float>;
#define NXR_RENDER_GUIDE_FRAGMENT OcclusionFragment
#define NXR_RENDER_GUIDE_READ(position) depthImage.read(position)
)msl";
    return source
        .append(R"msl(
#define NXR_RENDER_SSAO_DIRECTIONS_BEGIN constant float3 nxrSsaoDirections[64] = {
#define NXR_RENDER_SSAO_DIRECTIONS_END };
#define NXR_RENDER_GTAO_NOISE_BEGIN constant uint nxrGtaoNoise[25] = {
#define NXR_RENDER_GTAO_NOISE_END };
#define inversesqrt rsqrt
#define NXR_RENDER_OCCLUSION_DEPTH_PARAMETER , GuideDepth depthImage
#define NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT , depthImage
#define NXR_RENDER_OCCLUSION_COLOR_ARGUMENT , sourceImage
#define NXR_RENDER_OCCLUSION_NORMAL_ARGUMENT , normalImage
#define NXR_RENDER_SSR_MASK_ARGUMENT , selectionImage
#define NXR_RENDER_OCCLUSION_INPUT_PARAMETER , texture2d<float> sourceImage, GuideDepth depthImage, texture2d<float> normalImage, texture2d<float> selectionImage
#define NXR_RENDER_OCCLUSION_INPUT_ARGUMENT , sourceImage, depthImage, normalImage, selectionImage

float NxrOcclusionReadDepth(int2 pixel, int2 extent, GuideDepth depthImage) {
    return NXR_RENDER_GUIDE_READ(uint2(pixel.x, extent.y - 1 - pixel.y));
}

float4 NxrOcclusionReadColor(int2 pixel, int2 extent, texture2d<float> sourceImage) {
    return sourceImage.read(uint2(pixel.x, extent.y - 1 - pixel.y));
}

float NxrOcclusionSampleColor(float2 uv, texture2d<float> sourceImage) {
    constexpr sampler linearEdge(address::clamp_to_edge, filter::linear);
    return sourceImage.sample(linearEdge, float2(uv.x, 1.0 - uv.y), level(0.0)).r;
}

float3 NxrOcclusionReadNormal(int2 pixel, int2 extent, texture2d<float> normalImage) {
    return normalImage.read(uint2(pixel.x, extent.y - 1 - pixel.y)).rgb * 2.0 - 1.0;
}

bool NxrSsrReceives(int2 pixel, int2 extent, texture2d<float> selectionImage) {
    return selectionImage.read(uint2(pixel.x, extent.y - 1 - pixel.y)).r > 0.0;
}
)msl")
        .append(kMetalSsaoShaderCore)
        .append(kMetalSaoShaderCore)
        .append(kMetalGtaoShaderCore)
        .append(kMetalSsrShaderCore)
        .append(R"msl(
}

/*
 * Export both entry points in the global Metal library namespace.
 */
fragment float4 NXR_RENDER_GUIDE_FRAGMENT(Varying in [[stage_in]], constant float4* parameters [[buffer(0)]],
                             texture2d<float> sourceImage [[texture(0)]],
                             NXR_RENDER_GUIDE_NAMESPACE::GuideDepth depthImage [[texture(1)]],
                             texture2d<float> normalImage [[texture(2)]],
                             texture2d<float> selectionImage [[texture(3)]]) {
    int2 extent = int2(depthImage.get_width(), depthImage.get_height());
    float height = parameters[1].w == 7.0 ? parameters[3].y : float(extent.y);
    float2 rasterPoint = float2(in.position.x, height - in.position.y);
    return NXR_RENDER_GUIDE_NAMESPACE::NxrGeometryPost(rasterPoint, extent, parameters[0], parameters[1], parameters[2],
        parameters[3], parameters[4], parameters[5], parameters[6], parameters[7],
        sourceImage, depthImage, normalImage, selectionImage);
}
#undef NXR_RENDER_SSAO_DIRECTIONS_BEGIN
#undef NXR_RENDER_SSAO_DIRECTIONS_END
#undef NXR_RENDER_GTAO_NOISE_BEGIN
#undef NXR_RENDER_GTAO_NOISE_END
#undef inversesqrt
#undef NXR_RENDER_OCCLUSION_DEPTH_PARAMETER
#undef NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT
#undef NXR_RENDER_OCCLUSION_COLOR_ARGUMENT
#undef NXR_RENDER_OCCLUSION_NORMAL_ARGUMENT
#undef NXR_RENDER_SSR_MASK_ARGUMENT
#undef NXR_RENDER_OCCLUSION_INPUT_PARAMETER
#undef NXR_RENDER_OCCLUSION_INPUT_ARGUMENT
#undef NXR_RENDER_GUIDE_FRAGMENT
#undef NXR_RENDER_GUIDE_READ
#undef NXR_RENDER_GUIDE_NAMESPACE
)msl");
}

}  // namespace XOS::Nerion::Detail
#endif
