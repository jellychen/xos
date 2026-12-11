/**
 * @file shader-pass-fixture.h
 * @brief Authored shaders exercising stack input, three textures and both stages' uniforms.
 */

#ifndef NXR_BENCHMARK_SHADER_PASS_FIXTURE_H
#define NXR_BENCHMARK_SHADER_PASS_FIXTURE_H

namespace XOS::Nerion::Benchmark {

/**
 * @brief GLSL fragment compiled directly for GLES and offline for Vulkan.
 */
inline constexpr auto kShaderFixtureFragment = R"glsl(#version 300 es
#ifdef NXR_VULKAN
layout(location=0) in vec2 texcoord;
layout(set=0,binding=0) uniform sampler2D tDiffuse;
layout(set=0,binding=1) uniform sampler2D tAux0;
layout(set=0,binding=2) uniform sampler2D tAux1;
layout(set=0,binding=3) uniform sampler2D tAux2;
layout(push_constant) uniform Params { vec4 nxrParams[8]; };
#else
precision highp float;
in vec2 texcoord;
uniform sampler2D tDiffuse, tAux0, tAux1, tAux2;
uniform vec4 nxrParams[8];
#endif
layout(location=0) out vec4 color;
void main() {
    vec4 p = nxrParams[1];
    if (p.w > 0.5 && texcoord.x >= 0.875) discard;
    vec2 xy = texcoord + vec2(0.0, p.z * nxrParams[0].w);
#ifndef NXR_VULKAN
    xy.y = 1.0 - xy.y;
#endif
    vec4 base = texture(tDiffuse, xy);
    vec3 ink = vec3(texture(tAux0, texcoord).r, texture(tAux1, texcoord).g,
                    texture(tAux2, texcoord).b);
    color = vec4(base.bgr * p.x + base.a * ink * p.y, base.a);
}
)glsl";

/**
 * @brief GLSL vertex stage that changes the sampled X coordinate without moving coverage.
 */
inline constexpr auto kShaderFixtureVertex = R"glsl(#version 300 es
#ifdef NXR_VULKAN
layout(location=0) out vec2 texcoord;
layout(push_constant) uniform Params { vec4 nxrParams[8]; };
#define NXR_VERTEX gl_VertexIndex
#else
out vec2 texcoord;
uniform vec4 nxrParams[8];
#define NXR_VERTEX gl_VertexID
#endif
void main() {
    vec2 corner = vec2((NXR_VERTEX << 1) & 2, NXR_VERTEX & 2);
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
    texcoord = vec2(mix(corner.x, 1.0 - corner.x, nxrParams[2].x), corner.y);
#ifndef NXR_VULKAN
    texcoord.y = 1.0 - texcoord.y;
#endif
}
)glsl";

/**
 * @brief Metal fragment following the same texture and opacity math as the GLSL fixture.
 */
inline constexpr auto kShaderFixtureMetalFragment = R"msl(
#include <metal_stdlib>
using namespace metal;
struct Raster { float4 position [[position]]; float2 uv; };
fragment float4 NxrShaderFragment(
    Raster in [[stage_in]], constant float4* params [[buffer(0)]],
    texture2d<float> tDiffuse [[texture(0)]], texture2d<float> tAux0 [[texture(1)]],
    texture2d<float> tAux1 [[texture(2)]], texture2d<float> tAux2 [[texture(3)]],
    sampler primary [[sampler(0)]], sampler first [[sampler(1)]],
    sampler second [[sampler(2)]], sampler third [[sampler(3)]]) {
    float4 p = params[1];
    if (p.w > 0.5 && in.uv.x >= 0.875) discard_fragment();
    float4 base = tDiffuse.sample(primary, in.uv + float2(0.0, p.z * params[0].w));
    float3 ink = float3(tAux0.sample(first, in.uv).r, tAux1.sample(second, in.uv).g,
                        tAux2.sample(third, in.uv).b);
    return float4(base.bgr * p.x + base.a * ink * p.y, base.a);
}
)msl";

/**
 * @brief Metal vertex stage testing per-draw controls in a separately compiled library.
 */
inline constexpr auto kShaderFixtureMetalVertex = R"msl(
#include <metal_stdlib>
using namespace metal;
struct Raster { float4 position [[position]]; float2 uv; };
vertex Raster NxrShaderVertex(uint id [[vertex_id]], constant float4* params [[buffer(0)]]) {
    float2 corner = float2((id << 1) & 2, id & 2);
    return {float4(2.0 * corner.x - 1.0, 1.0 - 2.0 * corner.y, 0.0, 1.0),
            float2(mix(corner.x, 1.0 - corner.x, params[2].x), corner.y)};
}
)msl";

/**
 * @brief HLSL fragment covering four textures, independent samplers and transparent discard.
 */
inline constexpr auto kShaderFixtureD3d12Fragment = R"hlsl(
cbuffer Params : register(b0) { float4 nxrParams[8]; };
Texture2D tDiffuse : register(t0);
Texture2D tAux0 : register(t1);
Texture2D tAux1 : register(t2);
Texture2D tAux2 : register(t3);
SamplerState primary : register(s0);
SamplerState first : register(s1);
SamplerState second : register(s2);
SamplerState third : register(s3);
struct Raster { float4 position : SV_Position; float2 uv : TEXCOORD0; };
float4 NxrShaderFragment(Raster input) : SV_Target {
    const float2 uv = input.uv;
    const float4 p = nxrParams[1];
    if (p.w > 0.5 && uv.x >= 0.875) discard;
    const float4 base = tDiffuse.Sample(primary, uv + float2(0.0, p.z * nxrParams[0].w));
    const float3 ink = float3(tAux0.Sample(first, uv).r, tAux1.Sample(second, uv).g,
                              tAux2.Sample(third, uv).b);
    return float4(base.bgr * p.x + base.a * ink * p.y, base.a);
}
)hlsl";

/**
 * @brief HLSL vertex stage reading the same b0 controls while leaving raster coverage unchanged.
 */
inline constexpr auto kShaderFixtureD3d12Vertex = R"hlsl(
cbuffer Params : register(b0) { float4 nxrParams[8]; };
struct Raster { float4 position : SV_Position; float2 uv : TEXCOORD0; };
Raster NxrShaderVertex(uint id : SV_VertexID) {
    const float2 corner = float2((id << 1) & 2, id & 2);
    Raster output;
    output.position = float4(2.0 * corner.x - 1.0, 1.0 - 2.0 * corner.y, 0.0, 1.0);
    output.uv = float2(lerp(corner.x, 1.0 - corner.x, nxrParams[2].x), corner.y);
    return output;
}
)hlsl";

}  // namespace XOS::Nerion::Benchmark
#endif
