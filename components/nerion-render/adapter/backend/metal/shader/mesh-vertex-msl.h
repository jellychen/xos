/**
 * @file mesh-vertex-msl.h
 * @brief Packed input consumed by the Metal mesh vertex shader.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_MESH_VERTEX_MSL_H
#define NXR_RENDER_ADAPTER_METAL_MESH_VERTEX_MSL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Packed input consumed by the Metal mesh vertex shader.
 */
inline constexpr auto metalVertexType = R"msl(
struct Vertex {
    packed_float3 position;
    packed_float2 uv;
    packed_float3 normal;
    packed_float4 tangent;
};

void NxrVertexUvs(uint index, float2 primary, device const packed_float2* secondary,
                  float available, thread float4& uv01, thread float4& uv23) {
    // Only vertices with authored extra channels have a UV stream after their geometry.
    uv01 = float4(primary, 0.0, 0.0);
    uv23 = float4(0.0);
    if ((uint(available) & 1u) != 0u) {
        uint base = index * 3u;
        uv01.zw = float2(secondary[base]);
        uv23 = float4(float2(secondary[base + 1u]), float2(secondary[base + 2u]));
    }
}

float4 NxrVertexColor(uint index, device const packed_float4* colors, float available) {
    // The optional stream occupies no bytes on geometry without authored colors.
    return (uint(available) & 2u) != 0u ? float4(colors[index]) : float4(1.0);
}

float2 NxrTextureUv(float4 uv01, float4 uv23, float4 rowX, float4 rowY) {
    float channel = rowX.w;
    // Identity UV0 is the most common binding and needs no matrix work.
    if (channel < 0.0) {
        return uv01.xy;
    }
    float2 uv = channel < 1.0 ? uv01.xy :
        channel < 2.0 ? uv01.zw : channel < 3.0 ? uv23.xy : uv23.zw;
    float3 point = float3(uv, 1.0);
    return float2(dot(rowX.xyz, point), dot(rowY.xyz, point));
}

)msl";

}  // namespace XOS::Nerion::Detail
#endif
