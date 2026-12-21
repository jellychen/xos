/**
 * @file deformation-shader.h
 * @brief Metal helpers for applying relative morph deltas before skinning a vertex.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_DEFORMATION_SHADER_H
#define NXR_RENDER_ADAPTER_METAL_DEFORMATION_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Geometry and animated transforms consumed by all deformed Metal mesh stages.
 */
inline constexpr auto metalDeformation = R"msl(
struct SkinVertex {
    packed_float4 joints;
    packed_float4 weights;
};

float4x4 NxrSkinMatrix(SkinVertex influence, constant float4x4* palette) {
    const uint4 joints = uint4(float4(influence.joints));
    const float4 weights = float4(influence.weights);
    return palette[joints.x] * weights.x + palette[joints.y] * weights.y
         + palette[joints.z] * weights.z + palette[joints.w] * weights.w;
}

float3 NxrMorphDelta(device const float4* deltas, uint index, uint offset) {
    return offset == 0xffffffffu ? float3(0.0) : deltas[offset + index].xyz;
}

void NxrApplyMorph(uint index, uint count, constant uint4* entries, device const float4* deltas,
                   thread float3& position, thread float3& normal, thread float3& tangent,
                   thread float4& color) {
    if (count != 0 && entries[0].z == 0xfffffffdu) {
        // The precomputed RGB multiplier includes the base weight of absolute targets.
        color.rgb *= as_type<float3>(entries[0].xyw);
        ++entries;
        --count;
    }
    for (uint k = 0; k < count; ++k) {
        const uint4 entry = entries[k];
        const float weight = as_type<float>(entry.w);
        // Tagged RGBA entries leave the three vector streams untouched.
        if (entry.z == 0xfffffffeu) {
            color += deltas[entry.y + index] * weight;
            continue;
        }
        position += NxrMorphDelta(deltas, index, entry.x) * weight;
        normal += NxrMorphDelta(deltas, index, entry.y) * weight;
        tangent += NxrMorphDelta(deltas, index, entry.z) * weight;
    }
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
