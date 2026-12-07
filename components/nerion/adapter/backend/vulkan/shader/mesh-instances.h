/**
 * @file mesh-instances.h
 * @brief Read Vulkan rigid mesh instances from the prepared frame storage buffer.
 */

#ifndef NXR_ADAPTER_BACKEND_VULKAN_SHADER_MESH_INSTANCES_H
#define NXR_ADAPTER_BACKEND_VULKAN_SHADER_MESH_INSTANCES_H

namespace XOS::Nerion::Detail {

/**
 * @brief Decode the std430 vector layout of RasterInstance and apply the current sample offset.
 */
inline constexpr auto vulkanMeshInstances = R"glsl(
layout(std430,set=0,binding=1) readonly buffer MeshInstances { vec4 instanceWords[]; };

mat4 NxrInstanceMatrix(uint start) {
    return mat4(instanceWords[start], instanceWords[start + 1u],
                instanceWords[start + 2u], instanceWords[start + 3u]);
}

mat4 NxrInstanceClip(uint start, vec2 shift) {
    mat4 transform = NxrInstanceMatrix(start);
    for (int column = 0; column < 4; ++column) {
        transform[column].xy += shift * transform[column].w;
    }
    return transform;
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
