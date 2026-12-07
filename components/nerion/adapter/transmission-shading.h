/**
 * @file transmission-shading.h
 * @brief Portable glass refraction, cubic backdrop filtering and volume absorption.
 */

#ifndef NXR_ADAPTER_TRANSMISSION_SHADING_H
#define NXR_ADAPTER_TRANSMISSION_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the optical path through a surface and sample its opaque backdrop.
 * @details Append after NxrUnit is defined. The backend supplies NXR_BACKDROP_*
 * for texture operations, resource arguments and image row orientation.
 */
inline constexpr auto kTransmissionShadingFunctions = R"shader(/**
 * @brief Reconstruct one backdrop mip with a separable cubic B-spline.
 * @param uv Projected backdrop coordinates in the compositor's convention.
 * @param mip Integer backdrop level expressed as a floating-point value.
 * @return Filtered linear premultiplied RGBA.
 */
float4 NxrRefractionAtLevel(NXR_BACKDROP_PARAMETERS float2 uv, float mip) {
    float2 extent = NXR_BACKDROP_SIZE(mip);
    float2 pixel = clamp(uv, float2(0.0), float2(1.0)) * extent - 0.5;
    float2 cell = floor(pixel);
    float2 t = pixel - cell;
    float2 t2 = t * t;
    float2 t3 = t2 * t;
    float2 s = 1.0 - t;
    float2 left = (s * s * s) / 6.0;
    float2 center = (4.0 - 6.0 * t2 + 3.0 * t3) / 6.0;
    float2 right = t3 / 6.0;
    float2 nearWeight = left + center;
    float2 farWeight = 1.0 - nearWeight;
    float2 nearUV = (cell - 0.5 + center / nearWeight) / extent;
    float2 farUV = (cell + 1.5 + right / farWeight) / extent;
    // Pair the cubic weights into two bilinear fetches along each axis.
    float4 lower = mix(NXR_BACKDROP_SAMPLE(nearUV, mip),
                       NXR_BACKDROP_SAMPLE(float2(farUV.x, nearUV.y), mip), farWeight.x);
    float4 upper = mix(NXR_BACKDROP_SAMPLE(float2(nearUV.x, farUV.y), mip),
                       NXR_BACKDROP_SAMPLE(farUV, mip), farWeight.x);
    return mix(lower, upper, farWeight.y);
}

/**
 * @brief Filter each integer mip before blending so the cubic footprint stays in texels.
 * @param uv Projected backdrop coordinates.
 * @param mip Fractional level derived from material roughness and IOR.
 * @return Filtered linear premultiplied RGBA.
 */
float4 NxrRefractionSample(NXR_BACKDROP_PARAMETERS float2 uv, float mip) {
    float2 size = NXR_BACKDROP_SIZE(0);
    float maximum = floor(log2(max(size.x, size.y)));
    float lod = min(mip, maximum);
    float level = floor(lod);
    float4 nearValue = NxrRefractionAtLevel(NXR_BACKDROP_ARGUMENTS uv, level);
    // Integer requests can return without fetching the next level.
    if (lod == level) {
        return nearValue;
    }
    return mix(nearValue, NxrRefractionAtLevel(NXR_BACKDROP_ARGUMENTS uv, level + 1.0), lod - level);
}

/**
 * @brief Trace through the local thickness and convert the displacement to world units.
 * @param view Unit vector from the surface to the eye.
 * @param normal Unit interface normal.
 * @param ior Index of refraction for the current wavelength.
 * @param thickness Object-space thickness along the optical path.
 * @param modelScale World units per object unit along each axis.
 * @return Displacement to the exit point in world units.
 */
float3 NxrVolumeRay(float3 view, float3 normal, float ior, float thickness, float3 modelScale) {
    return NxrUnit(refract(-view, normal, 1.0 / ior)) * thickness * modelScale;
}

/**
 * @brief Project the exit of the transmission ray into the captured backdrop.
 * @param origin Entry point in world space.
 * @param ray Ray displacement in world space.
 * @param worldToClip Matrix used to capture the opaque view.
 * @param backdropUv Scale and offset of the view inside the backdrop texture.
 * @param mip Fractional backdrop level.
 * @return Premultiplied scene color under the displaced ray.
 */
float4 NxrVolumeBackdrop(NXR_BACKDROP_PARAMETERS float3 origin, float3 ray, float4x4 worldToClip,
                         float4 backdropUv, float mip) {
    float4 clip = worldToClip * float4(origin + ray, 1.0);
    // A ray behind the eye has no valid projection. Use the visible entry point instead.
    if (clip.w <= 0.0) {
        clip = worldToClip * float4(origin, 1.0);
    }
    float2 projected = clip.xy / clip.w * 0.5 + 0.5;
    return NxrRefractionSample(NXR_BACKDROP_ARGUMENTS projected * backdropUv.xy + backdropUv.zw, mip);
}

/**
 * @brief Evaluate Beer-Lambert attenuation along a transmitted ray.
 * @param color Transmittance at the material's reference attenuation distance.
 * @param depth World-space ray length divided by that reference distance.
 * @return Per-channel transmittance, or unity for a zero-length or unattenuated path.
 */
float3 NxrVolumeAbsorption(float3 color, float depth) {
    // The distance is measured along the actual wavelength's world-space ray.
    return depth > 0.0 ? pow(clamp(color, float3(1e-6), float3(1.0)), float3(depth))
                       : float3(1.0);
}
)shader";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_ADAPTER_TRANSMISSION_SHADING_H
