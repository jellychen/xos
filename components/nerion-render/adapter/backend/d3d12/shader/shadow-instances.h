/**
 * @file shadow-instances.h
 * @brief Depth-only instance vertex shader for an opaque shadow atlas face.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_SHADOW_INSTANCES_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_SHADOW_INSTANCES_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Read one light projection and optional positional Morph through the shared mesh SRVs.
 */
inline constexpr char kShadowInstanceShader[] = R"hlsl(
float4 ShadowInstanceVertex(float3 position : POSITION, uint vertex : SV_VertexID,
                            uint instance : SV_InstanceID) : SV_Position {
    const uint offset = instance * 80;
#ifdef NXR_RENDER_DEFORM
    const uint2 pose = placements.Load2(offset + 64);
    /*
     * Shadow batches keep only positional influences. Depth does not need to read or
     * interpolate the other deltas carried by the beauty vertex shader.
     */
    [loop]
    for (uint i = 0; i < pose.y; ++i) {
        const uint4 weight = morphWeights.Load4((pose.x + i) * 16);
        position += Delta(vertex, weight.x) * asfloat(weight.w);
    }
#endif
    return mul(InstanceMatrix(offset, InstanceVector(offset + 48)), float4(position, 1));
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
