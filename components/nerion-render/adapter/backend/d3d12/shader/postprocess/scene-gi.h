/**
 * @file scene-gi.h
 * @brief Bind portable diffuse ray gathering and history to the native D3D12 fullscreen passes.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_SCENE_GI_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_SCENE_GI_H

#include "emissive-diffuse-kernel.h"
#include "indirect-history-shading.h"
#include "screen-diffuse-kernel.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Compile the selected stage with top-down raster coordinates and shared material guides.
 * @param source Built-in HLSL source with the fullscreen vertex output and source image.
 * @param stage Zero for gather, one for filter, and two for the additive resolve.
 */
inline void AppendSceneIndirect(std::string& source, unsigned stage) {
    constexpr const char* kStage[]{
        "#define NXR_RENDER_GI_GATHER\n#define NXR_RENDER_GI_STAGE SceneGiGatherFragment\n",
        "#define NXR_RENDER_GI_FILTER\n#define NXR_RENDER_GI_STAGE SceneGiFilterFragment\n",
        "#define NXR_RENDER_GI_RESOLVE\n#define NXR_RENDER_GI_STAGE SceneGiResolveFragment\n"};
    source.append(kStage[stage])
        .append(R"hlsl(
Texture2D<float4> depthImage : register(t1);
Texture2D<float4> normalImage : register(t10);
Texture2D<float4> responseImage : register(t11);
ByteAddressBuffer emitterRecords : register(t2);

cbuffer SceneIndirectControls : register(b1) {
    column_major float4x4 giWorldToClip;
    column_major float4x4 clipToWorld;
    float4 trace;
    float4 resolve;
    float4 giExtent;
};

#define vec2 float2
#define vec3 float3
#define vec4 float4
#define ivec2 int2
#define uvec2 uint2
#define inversesqrt rsqrt
#define fract frac
#define mix lerp
#define inputImage image
#define worldToClip giWorldToClip
#define texelFetch(source, pixel, level) source.Load(int3(pixel, level))
#define filterAxis (resolve.w < 0.0 ? int2(0, 1) : int2(1, 0))
#define NXR_RENDER_GI_ENTRY float4 NXR_RENDER_GI_STAGE(Varying input) : SV_Target
#define NXR_RENDER_GI_RETURN(color) return (color)
#define NXR_RENDER_GI_NATIVE_PIXEL
#define NXR_RENDER_GI_CELL(extent) int2(input.position.xy)
#define NXR_RENDER_GI_XFORM(matrix, position) mul(matrix, position)
#define NXR_RENDER_GI_EXTENT int2(giExtent.xy)
#define NXR_RENDER_GI_INPUT_EXTENT int2(giExtent.zw)
#define NXR_RENDER_GI_OUTSIDE(q, size) (any(q < 0) || any(q >= size))
#define NXR_RENDER_GI_LOOP [loop]
#define NXR_RENDER_EMISSIVE_ANGLE(y, x) atan2(y, x)
#define NXR_RENDER_EMISSIVE_LOOP [loop]

/*
 * The native diffuse guide stores its linear reflectance directly in RGBA8.
 */
float3 NxrScreenDiffuse(float4 response) {
    return response.rgb;
}

float4 ReadEmitter(uint index) {
    return asfloat(emitterRecords.Load4(index * 16u));
}
)hlsl")
        .append(kD3D12EmissiveDiffuse)
        .append(kD3D12ScreenDiffuse);
}

/**
 * @brief Reproject the filtered diffuse radiance and record guides in the new retained atlas.
 * @param source Built-in HLSL source with the fullscreen vertex output and source image.
 */
inline void AppendSceneIndirectHistory(std::string& source) {
    source
        .append(R"hlsl(
Texture2D<float> depthImage : register(t1);
Texture2D<float4> normalImage : register(t10);
Texture2D<float4> previousImage : register(t11);

cbuffer SceneIndirectHistoryControls : register(b1) {
    column_major float4x4 previousProjection;
    column_major float4x4 clipToWorld;
    float4 previousEyeWeight;
    float4 eyeStride;
};

#define NXR_RENDER_HISTORY_PARAMETERS
#define NXR_RENDER_HISTORY_CURRENT(p, size) image.Load(int3(p, 0))
#define NXR_RENDER_HISTORY_PREVIOUS(p, size) previousImage.Load(int3(p, 0))
#define NXR_RENDER_HISTORY_DEPTH(p, extent) depthImage.Load(int3(p, 0))
#define NXR_RENDER_HISTORY_NORMAL(p, extent) normalImage.Load(int3(p, 0)).xyz
#define NXR_RENDER_HISTORY_TRANSFORM(matrix, position) mul(matrix, position)
#define fract frac
#define mix lerp
)hlsl")
        .append(kD3D12IndirectHistoryKernel)
        .append(R"hlsl(
float4 SceneGiHistoryFragment(Varying input) : SV_Target {
    uint width, height, fullWidth, fullHeight;
    image.GetDimensions(width, height);
    depthImage.GetDimensions(fullWidth, fullHeight);
    return NxrResolveIndirectHistory(int2(input.position.xy), int2(width, height),
        int2(fullWidth, fullHeight), int(eyeStride.w), clipToWorld, previousProjection,
        previousEyeWeight, eyeStride.xyz);
}
)hlsl");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
