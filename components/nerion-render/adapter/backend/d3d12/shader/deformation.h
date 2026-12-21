/**
 * @file deformation.h
 * @brief Apply immutable geometry morph streams and per-instance joint matrices on the GPU.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_DEFORMATION_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_DEFORMATION_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Match the shared native pose layout, applying morph targets before skinning.
 */
inline constexpr char kDeformationShader[] = R"hlsl(
ByteAddressBuffer morphWeights : register(t4);
ByteAddressBuffer morphStream : register(t5);

float3 Delta(uint index, uint offset) {
    return offset == 0xffffffffu ? 0.0 : asfloat(morphStream.Load4((index+offset)*16)).xyz;
}

/*
 * An individual pose starts at zero. A native batch addresses each placement's
 * independent weights in the shared buffer without changing the geometry stream.
 */
void MorphVertex(uint index, uint first, uint count, inout float3 position,
                 inout float3 normal, inout float3 tangent, inout float4 color) {
    [loop]
    for (uint i = 0; i < count; ++i) {
        uint4 record = morphWeights.Load4((first+i)*16);
        float weight = asfloat(record.w);
        if (record.z == 0xfffffffdu) {
            color.rgb *= asfloat(record.xyw);
        } else if (record.z == 0xfffffffeu) {
            color += asfloat(morphStream.Load4((record.y+index)*16))*weight;
        } else {
            position += Delta(index,record.x)*weight;
            normal += Delta(index,record.y)*weight;
            tangent += Delta(index,record.z)*weight;
        }
    }
}

#ifndef NXR_RENDER_INSTANCED
ByteAddressBuffer skinStream : register(t2);
ByteAddressBuffer jointPalette : register(t3);

float4x4 JointMatrix(uint index) {
    uint offset = index*64;
    return transpose(float4x4(asfloat(jointPalette.Load4(offset)),
                              asfloat(jointPalette.Load4(offset+16)),
                              asfloat(jointPalette.Load4(offset+32)),
                              asfloat(jointPalette.Load4(offset+48))));
}

void Deform(uint index, float2 pose, inout float3 position, inout float3 normal,
            inout float3 tangent, inout float4 color) {
    MorphVertex(index, 0, uint(pose.y), position, normal, tangent, color);
    if (pose.x > 0) {
        uint4 joints = uint4(asfloat(skinStream.Load4(index*32)));
        float4 weights = asfloat(skinStream.Load4(index*32+16));
        float4x4 skin = JointMatrix(joints.x)*weights.x + JointMatrix(joints.y)*weights.y +
                        JointMatrix(joints.z)*weights.z + JointMatrix(joints.w)*weights.w;
        position = mul(skin,float4(position,1)).xyz;
        normal = mul(skin,float4(normal,0)).xyz;
        tangent = mul(skin,float4(tangent,0)).xyz;
    }
}
#endif
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
