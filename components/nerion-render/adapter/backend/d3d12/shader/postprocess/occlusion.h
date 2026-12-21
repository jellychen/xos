/**
 * @file occlusion.h
 * @brief Expose the geometry post-processing kernels to D3D12.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_OCCLUSION_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_OCCLUSION_H

#include "gtao-shader.h"
#include "sao-shader.h"
#include "ssao-shader.h"
#include "ssr-shader.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Append SSAO, SAO, GTAO and SSR with D3D12 bindings and bottom-up kernel coordinates.
 * @param source Native source containing the common fullscreen declarations and samplers.
 */
inline void AppendOcclusionShader(std::string& source) {
    source
        .append(R"hlsl(
#define NXR_RENDER_SSAO_DIRECTIONS_BEGIN static const float3 nxrSsaoDirections[64] = {
#define NXR_RENDER_SSAO_DIRECTIONS_END };
#define NXR_RENDER_GTAO_NOISE_BEGIN static const uint nxrGtaoNoise[25] = {
#define NXR_RENDER_GTAO_NOISE_END };
#define mix lerp
#define inversesqrt rsqrt
#define NXR_RENDER_SAO_SEED_PHASE NxrD3dSaoSeedPhase
#define NXR_RENDER_OCCLUSION_DEPTH_PARAMETER
#define NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT
#define NXR_RENDER_OCCLUSION_COLOR_ARGUMENT
#define NXR_RENDER_OCCLUSION_NORMAL_ARGUMENT
#define NXR_RENDER_SSR_MASK_ARGUMENT
#define NXR_RENDER_OCCLUSION_INPUT_PARAMETER
#define NXR_RENDER_OCCLUSION_INPUT_ARGUMENT

Texture2D<float> occlusionDepth : register(t1);
Texture2D<float4> occlusionNormal : register(t10);
Texture2D<float4> occlusionSelection : register(t11);

cbuffer OcclusionControls : register(b1) {
    float4 occlusionParameters[8];
    float4 occlusionExtent;
};

/*
 * Kernels project positions in a lower-left raster. Flip the row at the attachment boundary
 * for consistent texel centers across Metal, Vulkan, GLES and D3D12.
 */
int3 OcclusionTexel(int2 pixel, int2 extent) {
    return int3(pixel.x, extent.y - 1 - pixel.y, 0);
}

float NxrOcclusionReadDepth(int2 pixel, int2 extent) {
    return occlusionDepth.Load(OcclusionTexel(pixel, extent));
}

float4 NxrOcclusionReadColor(int2 pixel, int2 extent) {
    return image.Load(OcclusionTexel(pixel, extent));
}

float NxrOcclusionSampleColor(float2 uv) {
    return image.SampleLevel(linearClamp, float2(uv.x, 1.0 - uv.y), 0).r;
}

float3 NxrOcclusionReadNormal(int2 pixel, int2 extent) {
    return occlusionNormal.Load(OcclusionTexel(pixel, extent)).rgb * 2.0 - 1.0;
}

bool NxrSsrReceives(int2 pixel, int2 extent) {
    return occlusionSelection.Load(OcclusionTexel(pixel, extent)).r > 0.0;
}

float NxrD3dSaoSeedPhase(int2 pixel, int2 extent) {
    /*
     * Match Metal's reciprocal viewport scale and fused arithmetic in the reference
     * spiral seed. A separately rounded product changes the angle after amplification.
     */
    const float2 uv = (float2(pixel) + 0.5) * rcp(float2(extent));
    const float phase = mad(uv.y, 78.233, uv.x * 12.9898);
    const float turns = floor(phase / 3.141592653589793);
    return mad(-turns, 3.141592653589793, phase);
}
)hlsl")
        .append(kD3D12SsaoShaderCore)
        .append(kD3D12SaoShaderCore)
        .append(kD3D12GtaoShaderCore)
        .append(kD3D12SsrShaderCore)
        .append(R"hlsl(
float4 OcclusionFragment(Varying input) : SV_Target {
    /*
     * SSR can trace at a reduced resolution. Its raster height differs from the depth
     * extent that the filtering kernel uses for texture loads.
     */
    const float rasterHeight = occlusionParameters[1].w == 7.0
        ? occlusionParameters[3].y : occlusionExtent.y;
    const float2 rasterPoint = float2(input.position.x, rasterHeight - input.position.y);
    return NxrGeometryPost(
        rasterPoint, int2(occlusionExtent.xy), occlusionParameters[0], occlusionParameters[1],
        occlusionParameters[2], occlusionParameters[3], occlusionParameters[4],
        occlusionParameters[5], occlusionParameters[6], occlusionParameters[7]);
}
)hlsl");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
