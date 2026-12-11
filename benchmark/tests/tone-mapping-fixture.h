/**
 * @file tone-mapping-fixture.h
 * @brief Author a luminance-weighted custom output curve for the native backends.
 */

#ifndef NXR_BENCHMARK_TONE_MAPPING_FIXTURE_H
#define NXR_BENCHMARK_TONE_MAPPING_FIXTURE_H

namespace XOS::Nerion::Benchmark {

/**
 * @brief Use identical GLES and Vulkan math while selecting their native texture coordinates.
 */
inline constexpr auto kToneMappingFixtureFragment = R"glsl(#version 300 es
#ifdef NXR_VULKAN
layout(location=0) in vec2 texcoord;
layout(set=0,binding=0) uniform sampler2D tDiffuse;
layout(push_constant) uniform Params { vec4 nxrParams[8]; };
#else
precision highp float;
in vec2 texcoord;
uniform sampler2D tDiffuse;
uniform vec4 nxrParams[8];
#endif
layout(location=0) out vec4 color;
void main() {
    vec2 uv = texcoord;
#ifndef NXR_VULKAN
    uv.y = 1.0 - uv.y;
#endif
    vec4 inputColor = texture(tDiffuse, uv);
    // Compress straight scene radiance, then restore the input coverage.
    vec3 radiance = inputColor.a > 0.0 ? inputColor.rgb / inputColor.a : vec3(0.0);
    radiance = max(radiance * nxrParams[7].w, vec3(0.0));
    float compression = 1.0 + nxrParams[1].x * dot(radiance, vec3(0.25, 0.5, 0.25));
    color = vec4(min(radiance / compression, vec3(1.0)) * inputColor.a, inputColor.a);
}
)glsl";

/**
 * @brief Apply the same application curve to the Metal fullscreen input.
 */
inline constexpr auto kToneMappingFixtureMetalFragment = R"msl(
#include <metal_stdlib>
using namespace metal;
struct Raster { float4 position [[position]]; float2 uv; };
fragment float4 NxrShaderFragment(
    Raster in [[stage_in]], constant float4* params [[buffer(0)]],
    texture2d<float> tDiffuse [[texture(0)]], sampler primary [[sampler(0)]]) {
    float4 inputColor = tDiffuse.sample(primary, in.uv);
    float3 radiance = inputColor.a > 0.0 ? inputColor.rgb / inputColor.a : float3(0.0);
    radiance = max(radiance * params[7].w, float3(0.0));
    float compression = 1.0 + params[1].x * dot(radiance, float3(0.25, 0.5, 0.25));
    return float4(min(radiance / compression, float3(1.0)) * inputColor.a, inputColor.a);
}
)msl";

/**
 * @brief Apply the shared application curve with HDR exposure read from D3D12 root constants.
 */
inline constexpr auto kToneMappingFixtureD3d12Fragment = R"hlsl(
cbuffer Params : register(b0) { float4 nxrParams[8]; };
Texture2D tDiffuse : register(t0);
SamplerState primary : register(s0);
struct Raster { float4 position : SV_Position; float2 uv : TEXCOORD0; };
float4 NxrShaderFragment(Raster input) : SV_Target {
    const float4 inputColor = tDiffuse.Sample(primary, input.uv);
    float3 radiance = inputColor.a > 0.0 ? inputColor.rgb / inputColor.a : 0.0;
    radiance = max(radiance * nxrParams[7].w, 0.0);
    const float compression = 1.0 + nxrParams[1].x * dot(radiance, float3(0.25, 0.5, 0.25));
    return float4(min(radiance / compression, 1.0) * inputColor.a, inputColor.a);
}
)hlsl";

}  // namespace XOS::Nerion::Benchmark
#endif
