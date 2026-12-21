/**
 * @file neutral-shading.h
 * @brief Vulkan neutral shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_NEUTRAL_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_NEUTRAL_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Convert exposed scene-linear RGB to linear display RGB.
 */
inline constexpr auto kVulkanNeutralShading = R"glsl(
float3 NxrNeutral(float3 exposed) {
    // Subtract the black offset equally so diffuse surface color is preserved.
    const float shoulder = 0.76;
    float darkest = min(exposed.r, min(exposed.g, exposed.b));
    float offset = darkest < 0.08 ? darkest * (1.0 - 6.25 * darkest) : 0.04;
    float3 color = exposed - offset;
    float peak = max(color.r, max(color.g, color.b));
    if (peak < shoulder) {
        return color;
    }

    // Compress the peak at constant hue, then desaturate the strongest highlights.
    const float range = 1.0 - shoulder;
    float compressed = 1.0 - range * range / (peak - shoulder + range);
    float chroma = 1.0 / (1.0 + 0.15 * (peak - compressed));
    return mix(float3(compressed), color * (compressed / peak), chroma);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_NEUTRAL_SHADING_H
