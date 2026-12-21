/**
 * @file vertex-height.h
 * @brief Sample authored height after deformation and before the native clip transform.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_VERTEX_HEIGHT_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_VERTEX_HEIGHT_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Share local-space vertex displacement between depth and normal shader families.
 */
inline constexpr char kVertexHeightShader[] = R"hlsl(
#ifdef NXR_RENDER_LIT_HEIGHT_PADDING
Texture2D vertexHeightMap : register(t25);
SamplerState vertexHeightSampler : register(s8);
#else
Texture2D vertexHeightMap : register(t24);
SamplerState vertexHeightSampler : register(s6);
#endif

/*
 * The height is sampled from the base level at a vertex. A mesh without a normal
 * at this vertex has no direction for the offset and keeps its original position.
 */
float3 DisplaceVertex(float3 position, float3 normal, float2 uv, float2 controls) {
    if (dot(normal, normal) > 0.0) {
        const float height = vertexHeightMap.SampleLevel(vertexHeightSampler, uv, 0).r;
        position += normalize(normal) * (height * controls.x + controls.y);
    }
    return position;
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
