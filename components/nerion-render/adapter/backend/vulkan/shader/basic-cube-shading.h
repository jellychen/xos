/**
 * @file basic-cube-shading.h
 * @brief Vulkan basic cube shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_BASIC_CUBE_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_BASIC_CUBE_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Share the Basic environment mapping rules between native forward shaders.
 */
inline constexpr auto kVulkanBasicCubeShading = R"glsl(
bool NxrBasicCubeEnabled(float mode, float4 cube) {
    return mode == -6.0 && cube.z > 0.0 && cube.x != 0.0;
}

float3 NxrBasicCubeIncident(float3 position, float4 eye) {
    return eye.w > 0.0 ? normalize(position - eye.xyz) : eye.xyz;
}

float3 NxrBasicCubeRay(float3 incident, float3 normal, float4 cube) {
    int flags = int(cube.w);
    normal = (flags & 4) != 0 ? -normal : normal;
    return (flags & 1) != 0 ? refract(incident, normal, cube.y) : reflect(incident, normal);
}

float3 NxrBasicCubeLookup(float3 ray, float3 backRay, float face, int flags,
                         float3 axisX, float3 axisY, float3 axisZ) {
    // Only the back command of a split transparent material uses the alternate ray.
    if ((flags & 8) != 0 && (flags & 1) != 0 && face < 0.0) {
        ray = backRay;
    }
    // Hosted cube captures already share the world axes. Uploaded faces use the loader X flip.
    float handedness = (flags & 2) != 0 ? 1.0 : -1.0;
    return float3(handedness * dot(axisX, ray), dot(axisY, ray), dot(axisZ, ray));
}

float3 NxrBasicCubeBlend(float3 surface, float3 cube, float operation, float weight) {
    if (operation == 1.0) {
        return mix(surface, surface * cube, weight);
    }
    return operation == 2.0 ? mix(surface, cube, weight) : surface + weight * cube;
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_BASIC_CUBE_SHADING_H
