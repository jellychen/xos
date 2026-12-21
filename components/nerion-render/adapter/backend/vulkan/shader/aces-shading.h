/**
 * @file aces-shading.h
 * @brief Vulkan ACES shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ACES_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ACES_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Map linear sRGB radiance through the ACES filmic fit at the supplied exposure.
 */
inline constexpr auto kVulkanAcesShading = R"glsl(
float3 NxrAces(float3 sceneColor, float exposure) {
    // Convert linear sRGB into ACES AP1 for the Stephen Hill RRT/ODT fit.
    float3x3 inputMatrix = float3x3(
        float3(0.59719, 0.07600, 0.02840),
        float3(0.35458, 0.90834, 0.13383),
        float3(0.04823, 0.01566, 0.83777));
    float3x3 outputMatrix = float3x3(
        float3(1.60475, -0.10208, -0.00327),
        float3(-0.53108, 1.10813, -0.07276),
        float3(-0.07367, -0.00605, 1.07602));
    float3 color = inputMatrix * (sceneColor * (exposure / 0.6));
    float3 p = color * (color + 0.0245786) - 0.000090537;
    float3 q = color * (0.983729 * color + 0.4329510) + 0.238081;
    return outputMatrix * (p / q);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ACES_SHADING_H
