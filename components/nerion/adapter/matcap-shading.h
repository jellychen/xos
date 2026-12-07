/**
 * @file matcap-shading.h
 * @brief Shared view-space material-capture projection and coverage evaluation.
 */

#ifndef NXR_ADAPTER_MATCAP_SHADING_H
#define NXR_ADAPTER_MATCAP_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the baked sphere in linear light using each backend's native samplers.
 */
inline constexpr auto matcapShading = R"shader(
#ifndef NXR_MATCAP_PARAMETERS
#define NXR_MATCAP_PARAMETERS
#define NXR_MATCAP_ARGUMENTS
#endif

float4 NxrMatcapColor(NXR_MATCAP_PARAMETERS float4 base, float3 position, float3 normal,
                     float2 alphaUv, float4 raster, float4x4 worldToView, NxrFogData fog,
                     int maps, float opacity, float cutoff, bool transparent) {
    // Even for an orthographic camera, the reference sphere is aligned with the direction
    // from the view-space surface point to the camera origin.
    float3 view = NxrUnit(-(worldToView * float4(position, 1.0)).xyz);
    float3 viewNormal = NxrUnit((worldToView * float4(normal, 0.0)).xyz);
    float3 across = NxrUnit(float3(view.z, 0.0, -view.x));
    float3 up = cross(view, across);
    float2 disk = float2(dot(across, viewNormal), dot(up, viewNormal)) * 0.495 + 0.5;
    // Reserve a small margin at the disk's rim and sample the engine's top-down image.
    float3 tint = (maps & 2097152) != 0
        ? NXR_SAMPLE(propertyMap, float2(disk.x, 1.0 - disk.y)).rgb
        : float3(mix(0.2, 0.8, disk.y));
    if ((maps & 8) != 0) {
        base.a *= NXR_SAMPLE(aoMap, alphaUv).g;
    }
    // Leave derivative-dependent texture sampling before the fragment-dependent cutoff.
    if (NXR_ALPHA_TEST && base.a * opacity < cutoff) {
        NXR_DISCARD();
    }
    float alpha = opacity * (transparent ? NxrSaturate(base.a) : 1.0);
    float visibility = NxrFogVisibility(raster, fog, (maps & 524288) != 0);
    return NxrFogged(float4(base.rgb * tint * alpha, alpha), fog, visibility);
}
)shader";

}  // namespace XOS::Nerion::Detail
#endif
