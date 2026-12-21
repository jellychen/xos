/**
 * @file shadows.h
 * @brief Connect native depth comparison and shader bindings to the shadow filter.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_SHADOWS_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_SHADOWS_H

#include "shadow-lighting.h"

#include <string>
#include <string_view>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Bind depth-only fragment entries for clipped and alpha-tested casters.
 */
inline constexpr char kShadowMaskShader[] = R"hlsl(
void ShadowClip(Varying input) {
    ClipShadowMesh(input.position);
}

void ShadowMask(Varying input) {
    ClipShadowMesh(input.position);
    float alpha = tint.z > 0 ? image.Sample(materialSampler,input.uv).a : 1;
    clip(tint.a * input.color.a * alpha - coverage.x);
}
)hlsl";

/**
 * @brief Compile the extra UV varying only when the caster has an independent alpha map.
 */
inline constexpr char kShadowAlphaShader[] = R"hlsl(
cbuffer ShadowAlphaCoordinates : register(b1) {
    float4 alphaUvX;
    float4 alphaUvY;
};

Texture2D shadowAlphaMap : register(t21);
SamplerState shadowAlphaSampler : register(s3);

struct ShadowAlphaVarying {
    float4 position : SV_Position;
    float4 uv : TEXCOORD0;
    float alpha : COLOR0;
};

/*
 * Reuse the rigid or deformed vertex stage, then pack both affine texture coordinates
 * into one interpolant. The alpha map may address a different mesh UV channel.
 */
ShadowAlphaVarying ShadowAlphaVertex(float3 position : POSITION, float4 color : COLOR,
                                    float2 uv : TEXCOORD, float2 uv1 : TEXCOORD1,
                                    float2 uv2 : TEXCOORD2, float2 uv3 : TEXCOORD3,
                                    uint index : SV_VertexID) {
    const Varying base = MeshVertex(position, color, uv, uv1, uv2, uv3, index);
    ShadowAlphaVarying result;
    result.position = base.position;
    result.uv = float4(base.uv, TextureUv(float4(uv, uv1), float4(uv2, uv3), alphaUvX, alphaUvY));
    result.alpha = base.color.a;
    return result;
}

void ShadowAlphaFragment(ShadowAlphaVarying input) {
    ClipShadowMesh(input.position);
    const float base = tint.z > 0.0 ? image.Sample(materialSampler, input.uv.xy).a : 1.0;
    const float alpha = shadowAlphaMap.Sample(shadowAlphaSampler, input.uv.zw).g;
    clip(tint.a * input.alpha * base * alpha - coverage.x);
}
)hlsl";

/**
 * @brief Compile one depth sampling algorithm with HLSL syntax and native comparison sampling.
 * @param source Raster shader text to which the shadow declarations and lookups are appended.
 */
inline void AppendShadowSampling(std::string& source) {
    source.append(R"hlsl(
#define NXR_RENDER_MAX_LIGHTS 64
#define NXR_RENDER_SHADOW_FACES 24
#define NXR_RENDER_SHADOW_PROJECT(matrix, vector) mul(matrix, vector)
#define NXR_RENDER_SHADOW_DISK(a,b,c,d,e) {a,b,c,d,e}
#define NXR_RENDER_SHADOW_PARAMETERS
#define NXR_RENDER_SHADOW_ARGUMENTS
#define NXR_RENDER_SHADOW_UV_Y(y) (0.5 - (y) * 0.5)
#define NXR_RENDER_SHADOW_OFFSET_Y(y) (-(y))
#define NXR_RENDER_SHADOW_COMPARE(uv,depth) shadowMap.SampleCmpLevelZero(shadowSampler, uv, depth)
#define NXR_RENDER_SHADOW_READ(uv) shadowMap.SampleLevel(pointClamp, uv, 0)
#define mix lerp
#define fract frac
#define NXR_RENDER_USE_SHADOWS 1
Texture2D<float> shadowMap : register(t11);
SamplerComparisonState shadowSampler : register(s7);

float3 NxrUnit(float3 value) { return value * rsqrt(max(dot(value,value),1e-20)); }

)hlsl");
    source.append(kD3D12ShadowLightingType);
    source.append("cbuffer ShadowConstants : register(b3) { ShadowData shadowData; };\n");

    /*
     * HLSL uses a scalar cast for broadcast. Metal and GLSL spell the same operation as
     * a vector constructor. Translate just those scalar constructors before compilation.
     */
    std::string filters{kD3D12ShadowLightingFunctions};
    for (const auto scalar : {"0.0", "0.5", "-0.002", "0.002", "shadowData.atlas.w - 0.5"}) {
        const auto from = "float2(" + std::string{scalar} + ")";
        const auto to   = "(float2)(" + std::string{scalar} + ")";
        for (auto i = filters.find(from); i != std::string::npos;
             i      = filters.find(from, i + to.size())) {
            filters.replace(i, from.size(), to);
        }
    }
    const std::string_view from = "float3(0.0)";
    const std::string_view to   = "(float3)0.0";
    for (auto i = filters.find(from); i != std::string::npos;
         i      = filters.find(from, i + to.size())) {
        filters.replace(i, from.size(), to);
    }
    source.append(filters).append("#undef mix\n#undef fract\n");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
