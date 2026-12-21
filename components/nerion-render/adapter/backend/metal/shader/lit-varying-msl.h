/**
 * @file lit-varying-msl.h
 * @brief Interpolated data shared by Metal's lit vertex and fragment entry points.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_LIT_VARYING_MSL_H
#define NXR_RENDER_ADAPTER_METAL_LIT_VARYING_MSL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Stage outputs used to reconstruct the tangent frame and evaluate world-space lighting.
 */
inline constexpr auto metalLitVaryingType = R"msl(
struct LitVarying {
    float4 position [[position]];
    float2 uv;
    float3 worldPosition;
    float4 worldNormalAndClipW;
    float4 worldTangent;
    float3 worldBitangent;
    float4 uv01;
    float4 uv23;
    float4 volumeUv;
    float4 vertexColor;
    float2 clipDepth;
    float3 hashPosition;
    float2 cornerWeights;
    float3 generatedDirection;
    float4 layerColor;
    float3 graphTangent;
};
)msl";

}  // namespace XOS::Nerion::Detail
#endif
