/**
 * @file environment-box-shading.h
 * @brief Vulkan environment box shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ENVIRONMENT_BOX_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ENVIRONMENT_BOX_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Ray-box exit test before rotating and sampling a cubemap.
 */
inline constexpr auto kVulkanEnvironmentBoxShading = R"glsl(
float3 NxrEnvironmentBoxDirection(float3 ray, float3 position, float4 capture,
                                  float3 low, float3 high) {
    if (capture.w == 0.0) {
        return ray;
    }
    // This probe represents the room from its interior. Other receivers use the distant lookup.
    float3 inside = step(low, position) * step(position, high);
    if (inside.x * inside.y * inside.z == 0.0) {
        return ray;
    }
    // Parallel axes cannot produce an exit, even if the receiver lies exactly on their planes.
    float3 magnitude = abs(ray);
    float3 face = mix(low, high, step(float3(0.0), ray));
    float3 distance = abs(face - position) / max(magnitude, float3(1e-7));
    distance += (1.0 - step(float3(1e-7), magnitude)) * 3e38;
    float exitDistance = min(distance.x, min(distance.y, distance.z));
    float3 direction = (position - capture.xyz) + ray * exitDistance;
    float3 absolute = abs(direction);
    // Face selection is scale-invariant. Keep a forward vector for a degenerate reflection.
    return exitDistance < 3e38 && max(absolute.x, max(absolute.y, absolute.z)) > 1e-20
        ? direction : ray;
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ENVIRONMENT_BOX_SHADING_H
