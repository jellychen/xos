/**
 * @file capture-prefilter.h
 * @brief Direct3D 12 fullscreen bindings for live cubemap convolution.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_CAPTURE_PREFILTER_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_CAPTURE_PREFILTER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Read the source atlas through the standard fullscreen texture and sampler.
 */
inline constexpr auto capturePrefilterD3D12Prelude = R"hlsl(
Texture2D<float4> inputAtlas : register(t0);
SamplerState linearClamp : register(s0);

/*
 * The shared kernel can also take image handles as parameters for Metal.
 */
#define NXR_RENDER_SOURCE uint unusedImage
#define NXR_RENDER_IMAGE 0u
#define NXR_RENDER_READ(uv) inputAtlas.SampleLevel(linearClamp, (uv), 0.0).rgb
#define NXR_RENDER_FETCH(pixel) inputAtlas.Load(int3((pixel), 0)).rgb
#define NXR_RENDER_NATIVE_CAPTURE_UV(uv) (uv)
#define inversesqrt rsqrt
#define mix lerp
/*
 * Keep sample loops in bytecode so the driver compiles one copy of the integrand.
 */
#define NXR_RENDER_CAPTURE_LOOP [loop]
)hlsl";

/**
 * @brief Use top-down SV_Position to address the shared atlas layout directly.
 */
inline constexpr auto capturePrefilterD3D12Main = R"hlsl(
cbuffer FilterUniforms : register(b0) {
    float4 inputInfo;
    float4 outputInfo;
    float4 layoutInfo;
};

float4 NxrShaderFragment(float4 position : SV_Position) : SV_Target {
    return NxrFilterCapture(NXR_RENDER_IMAGE, int2(position.xy), inputInfo, outputInfo, layoutInfo);
}
)hlsl";

}  // namespace XOS::Nerion::Detail
#endif
