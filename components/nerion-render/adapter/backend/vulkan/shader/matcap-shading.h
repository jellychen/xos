/**
 * @file matcap-shading.h
 * @brief Vulkan matcap shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_MATCAP_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_MATCAP_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the baked sphere in linear light using the bound samplers.
 */
inline constexpr auto kVulkanMatcapShading = R"glsl(
#ifndef NXR_RENDER_MATCAP_PARAMETERS
#define NXR_RENDER_MATCAP_PARAMETERS
#define NXR_RENDER_MATCAP_ARGUMENTS
#endif

#ifndef NXR_RENDER_MATCAP_TRANSFORM
#define NXR_RENDER_MATCAP_TRANSFORM(matrix, value) ((matrix) * (value))
#endif

float2 NxrMatcapDisk(float3 position, float3 normal, float4x4 worldToView) {
    // Even for an orthographic camera, the reference sphere is aligned with the direction
    // from the view-space surface point to the camera origin.
    float3 view = NxrUnit(-NXR_RENDER_MATCAP_TRANSFORM(worldToView, float4(position, 1.0)).xyz);
    float3 viewNormal = NxrUnit(NXR_RENDER_MATCAP_TRANSFORM(worldToView, float4(normal, 0.0)).xyz);
    float3 across = NxrUnit(float3(view.z, 0.0, -view.x));
    float3 up = cross(view, across);
    return float2(dot(across, viewNormal), dot(up, viewNormal)) * 0.495 + 0.5;
}

#ifndef NXR_RENDER_MATCAP_PROJECTION_ONLY
float4 NxrMatcapColor(NXR_RENDER_MATCAP_PARAMETERS float4 base, float3 position, float3 normal,
                     float2 alphaUv, float4 raster, float4x4 worldToView, NxrFogData fog,
                     int maps, float opacity, float cutoff, bool transparent, float4 rasterCoverage) {
    float2 disk = NxrMatcapDisk(position, normal, worldToView);
    // Reserve a small margin at the disk's rim and sample the engine's top-down image.
    float3 tint = (maps & 2097152) != 0
        ? NXR_RENDER_SAMPLE(propertyMap, float2(disk.x, 1.0 - disk.y)).rgb
        : float3(mix(0.2, 0.8, disk.y));
    if ((maps & 8) != 0) {
        base.a *= NXR_RENDER_SAMPLE(aoMap, alphaUv).g;
    }
    if (rasterCoverage.w > 0.0) {
        float alpha = base.a * opacity * rasterCoverage.z;
        if (rasterCoverage.x > 0.0) {
            alpha = NxrAlphaCoverage(alpha, cutoff);
        }
        if (alpha < rasterCoverage.w || (rasterCoverage.x <= 0.0 && alpha < cutoff)) {
            NXR_RENDER_DISCARD();
        }
        float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
        bool blend = rasterCoverage.y > 0.0;
        return NxrCoverageColor(float4(base.rgb * tint, blend ? alpha : 1.0), fog, visibility, blend);
    }
    // Leave derivative-dependent texture sampling before the fragment-dependent cutoff.
    if (rasterCoverage.x > 0.0) {
        float alpha = NxrAlphaCoverage((base.a * opacity) * rasterCoverage.z, cutoff);
        if (alpha == 0.0) {
            NXR_RENDER_DISCARD();
        }
        float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
        return NxrCoverageColor(float4(base.rgb * tint, alpha), fog, visibility, rasterCoverage.y > 0.0);
    }
    if (NXR_RENDER_ALPHA_TEST && base.a * opacity < cutoff) {
        NXR_RENDER_DISCARD();
    }
    float alpha = opacity * (transparent ? NxrSaturate(base.a) : 1.0);
    float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
    return NxrFogged(float4(base.rgb * tint * alpha, alpha), fog, visibility);
}
#endif

#undef NXR_RENDER_MATCAP_TRANSFORM
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_MATCAP_SHADING_H
