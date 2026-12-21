/**
 * @file unreal-bloom-composite.h
 * @brief Sum the five already filtered Unreal Bloom levels on D3D12.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_UNREAL_BLOOM_COMPOSITE_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_UNREAL_BLOOM_COMPOSITE_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Read each physical scratch target once and retain the halo's derived coverage.
 * @details The fullscreen program reuses scene image roots and the first five draw registers.
 */
inline constexpr char kUnrealBloomCompositeShader[] = R"hlsl(
cbuffer BloomGains : register(b0) {
    float4 gains[5];
};

Texture2D level0 : register(t0);
Texture2D level1 : register(t1);
Texture2D level2 : register(t10);
Texture2D level3 : register(t11);
Texture2D level4 : register(t20);
SamplerState linearClamp : register(s0);

/*
 * Match the complete ScreenVertex signature, including the leading system value.
 * Both native D3D12 and the shader translator then assign the same input registers.
 */
struct BloomVarying {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : COLOR0;
    float eyeDepth : TEXCOORD7;
};

float4 UnrealBloomCompositeFragment(BloomVarying input) : SV_Target {
    const float2 uv = input.uv;
    const float3 halo =
        level0.SampleLevel(linearClamp,uv,0).rgb*gains[0].rgb +
        level1.SampleLevel(linearClamp,uv,0).rgb*gains[1].rgb +
        level2.SampleLevel(linearClamp,uv,0).rgb*gains[2].rgb +
        level3.SampleLevel(linearClamp,uv,0).rgb*gains[3].rgb +
        level4.SampleLevel(linearClamp,uv,0).rgb*gains[4].rgb;
    return float4(halo,max(halo.r,max(halo.g,halo.b)));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
