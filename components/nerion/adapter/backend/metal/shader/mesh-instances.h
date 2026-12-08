/**
 * @file mesh-instances.h
 * @brief Metal vertex data addressed by native instance ID.
 */

#ifndef NXR_ADAPTER_BACKEND_METAL_SHADER_MESH_INSTANCES_H
#define NXR_ADAPTER_BACKEND_METAL_SHADER_MESH_INSTANCES_H

namespace XOS::Nerion::Detail {

/**
 * @brief Device-buffer layout matching RasterInstance on the CPU.
 */
inline constexpr auto metalMeshInstances = R"msl(
struct NxrRasterInstance { float4x4 transform; float4x4 model; float4x4 normal; float4 tint; };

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
