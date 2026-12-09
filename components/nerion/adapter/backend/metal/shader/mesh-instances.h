/**
 * @file mesh-instances.h
 * @brief Metal vertex data addressed by native instance ID.
 */

#ifndef NXR_ADAPTER_BACKEND_METAL_SHADER_MESH_INSTANCES_H
#define NXR_ADAPTER_BACKEND_METAL_SHADER_MESH_INSTANCES_H

namespace XOS::Nerion::Detail {

/**
 * @brief Full device-buffer records and compact placements with per-command bases.
 */
inline constexpr auto metalMeshInstances = R"msl(
struct NxrRasterInstance { float4x4 transform; float4x4 model; float4x4 normal; float4 tint; };

inline NxrRasterInstance NxrLoadInstance(device const float4* records,
                                        constant float4* controls, uint instance) {
    if (controls[0].z == 0.0f) {
        return reinterpret_cast<device const NxrRasterInstance*>(records)[instance];
    }
    // Only the two origins and tint vary by instance. The uniform basis preserves all the
    // original matrix columns, including mirrored orientation in normal[3].w.
    const uint first = instance * 3;
    return {float4x4(controls[1], controls[2], controls[3], records[first]),
            float4x4(controls[4], controls[5], controls[6], records[first + 1]),
            float4x4(controls[7], controls[8], controls[9], controls[10]),
            records[first + 2]};
}

float4x4 NxrInstanceClip(float4x4 transform, float2 shift) {
    if (shift.x != 0.0 || shift.y != 0.0) {
        // Apply the same row translation as the noninstanced path before projecting a vertex.
        for (uint column = 0; column < 4; ++column) {
            const float4 centered = transform[column];
            transform[column] = float4(centered.xy + shift * centered.w, centered.zw);
        }
    }
    return transform;
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
