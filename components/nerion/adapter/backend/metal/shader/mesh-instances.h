/**
 * @file mesh-instances.h
 * @brief Metal vertex data addressed by native instance ID.
 */

#ifndef NXR_ADAPTER_BACKEND_METAL_SHADER_MESH_INSTANCES_H
#define NXR_ADAPTER_BACKEND_METAL_SHADER_MESH_INSTANCES_H

namespace XOS::Nerion::Detail {

/**
 * @brief Constant-buffer layout matching RasterInstance on the CPU.
 */
inline constexpr auto metalMeshInstances = R"msl(
struct NxrRasterInstance { float4x4 transform; float4x4 model; float4x4 normal; float4 tint; };
)msl";

}  // namespace XOS::Nerion::Detail
#endif
