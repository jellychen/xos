/**
 * @file matcap-shading.h
 * @brief Vulkan matcap shader.
 */

#ifndef NXR_ADAPTER_BACKEND_VULKAN_SHADER_MATCAP_SHADING_H
#define NXR_ADAPTER_BACKEND_VULKAN_SHADER_MATCAP_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Apply opacity and fog to a baked sphere or analytic viewport color in linear light.
 */
inline constexpr auto kVulkanMatcapShading = R"glsl(
#ifndef NXR_MATCAP_PARAMETERS
#define NXR_MATCAP_PARAMETERS
#define NXR_MATCAP_ARGUMENTS
#endif

#ifndef NXR_MATCAP_TRANSFORM
#define NXR_MATCAP_TRANSFORM(matrix, value) ((matrix) * (value))
#endif

float2 NxrMatcapDisk(float3 position, float3 normal, float4x4 worldToView) {
    // Even for an orthographic camera, the reference sphere is aligned with the direction
    // from the view-space surface point to the camera origin.
    float3 view = NxrUnit(-NXR_MATCAP_TRANSFORM(worldToView, float4(position, 1.0)).xyz);
    float3 viewNormal = NxrUnit(NXR_MATCAP_TRANSFORM(worldToView, float4(normal, 0.0)).xyz);
    float3 across = NxrUnit(float3(view.z, 0.0, -view.x));
    float3 up = cross(view, across);
    return float2(dot(across, viewNormal), dot(up, viewNormal)) * 0.495 + 0.5;
}

#ifndef NXR_MATCAP_PROJECTION_ONLY
float4 NxrViewColor(NXR_MATCAP_PARAMETERS float4 base, float3 position, float3 normal,
                     float4 studio, bool orthographic,
                     float2 alphaUv, float4 raster, float4x4 worldToView, NxrFogData fog,
                     int maps, float opacity, float cutoff, bool transparent, float4 rasterCoverage) {
    /*
     * This uniform branch keeps the analytical lights separate from the
     * texture projection. Both paths then share the same coverage rules.
     */
    float3 rgb;
    if (studio.w > 0.0) {
        rgb = NxrInspectColor(base.rgb, position, normal, worldToView, orthographic, studio.xyz);
    } else {
        float2 disk = NxrMatcapDisk(position, normal, worldToView);
        float3 tint = (maps & 2097152) != 0
            ? NXR_SAMPLE(propertyMap, float2(disk.x, 1.0 - disk.y)).rgb
            : float3(mix(0.2, 0.8, disk.y));
        rgb = base.rgb * tint;
    }
    if ((maps & 8) != 0) {
        base.a *= NXR_SAMPLE(aoMap, alphaUv).g;
    }
    if (rasterCoverage.w > 0.0) {
        float alpha = base.a * opacity * rasterCoverage.z;
        if (rasterCoverage.x > 0.0) {
            alpha = NxrAlphaCoverage(alpha, cutoff);
        }
        if (alpha < rasterCoverage.w || (rasterCoverage.x <= 0.0 && alpha < cutoff)) {
            NXR_DISCARD();
        }
        float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
        bool blend = rasterCoverage.y > 0.0;
        return NxrCoverageColor(float4(rgb, blend ? alpha : 1.0), fog, visibility, blend);
    }
    // Leave derivative-dependent texture sampling before the fragment-dependent cutoff.
    if (rasterCoverage.x > 0.0) {
        float alpha = NxrAlphaCoverage((base.a * opacity) * rasterCoverage.z, cutoff);
        if (alpha == 0.0) {
            NXR_DISCARD();
        }
        float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
        return NxrCoverageColor(float4(rgb, alpha), fog, visibility, rasterCoverage.y > 0.0);
    }
    if (NXR_ALPHA_TEST && base.a * opacity < cutoff) {
        NXR_DISCARD();
    }
    float alpha = opacity * (transparent ? NxrSaturate(base.a) : 1.0);
    float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
    return NxrFogged(float4(rgb * alpha, alpha), fog, visibility);
}
#endif

#undef NXR_MATCAP_TRANSFORM
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_ADAPTER_BACKEND_VULKAN_SHADER_MATCAP_SHADING_H
