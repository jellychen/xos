/**
 * @file toon-shading.h
 * @brief Vulkan toon shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_TOON_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_TOON_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Convert signed light alignment to the authored ramp or the default two-level response.
 */
inline constexpr auto kVulkanToonShading = R"glsl(
#ifndef NXR_RENDER_TOON_PARAMETERS
#define NXR_RENDER_TOON_PARAMETERS
#define NXR_RENDER_TOON_ARGUMENTS
#endif

float NxrToonIrradiance(NXR_RENDER_TOON_PARAMETERS float alignment, bool mapped) {
    // The whole signed cosine range addresses the ramp, including the side facing away.
    float coordinate = 0.5 + 0.5 * alignment;
    if (mapped) {
        return NXR_RENDER_SAMPLE(specularColorMap, float2(coordinate, 0.0)).r;
    }
    // Keep the edge about one fragment wide and define the threshold for planar normals.
    float radius = max(0.5 * fwidth(coordinate), 1e-6);
    return 0.7 + 0.3 * smoothstep(0.7 - radius, 0.7 + radius, coordinate);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_TOON_SHADING_H
