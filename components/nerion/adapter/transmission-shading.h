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
#ifdef NXR_BACKDROP_COMBINE_DIVISIONS
    float2 s = 1.0 - t;
    float2 left = (s * s * s) * (1.0 / 6.0);
    float2 right = (t * t * t) * (1.0 / 6.0);
    float2 farWeight = (1.0 + t * (3.0 + t * (3.0 - 2.0 * t))) * (1.0 / 6.0);
    float2 nearWeight = 1.0 - farWeight;
    // Each pair weight lies between 1/6 and 5/6. Use their product to share one reciprocal.
    // Writing the near tap with the leftmost coefficient avoids evaluating its complement.
    float2 offsetScale = 1.0 / (nearWeight * farWeight);
    float2 texelSize = 1.0 / extent;
    float2 nearUV = (cell + 0.5 - left * farWeight * offsetScale) * texelSize;
    float2 farUV = (cell + 1.5 + right * nearWeight * offsetScale) * texelSize;
#else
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
#endif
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
 * @param size Base extent of the nonuniform backdrop in texels.
 * @param mip Fractional level derived from material roughness and IOR.
 * @return Filtered linear premultiplied RGBA.
 */
float4 NxrRefractionSample(NXR_BACKDROP_PARAMETERS float2 uv, float2 size, float mip) {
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
 * @param size Base extent of the nonuniform backdrop in texels.
 * @param mip Fractional backdrop level.
 * @return Premultiplied scene color under the displaced ray.
 */
float4 NxrVolumeBackdrop(NXR_BACKDROP_PARAMETERS float3 origin, float3 ray, float4x4 worldToClip,
                         float4 backdropUv, float2 size, float mip) {
    float4 clip = worldToClip * float4(origin + ray, 1.0);
    // A ray behind the eye has no valid projection. Use the visible entry point instead.
    if (clip.w <= 0.0) {
        clip = worldToClip * float4(origin, 1.0);
    }
    float2 projected = clip.xy / clip.w * 0.5 + 0.5;
    return NxrRefractionSample(NXR_BACKDROP_ARGUMENTS projected * backdropUv.xy + backdropUv.zw,
                              size, mip);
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

/**
 * @brief Return incident premultiplied color and the corresponding material transmittance.
 */
struct NxrTransmittedLight {
    float4 incident;
    float3 attenuation;
};

/**
 * @brief Reconstruct an optical backdrop while preserving per-wavelength absorption.
 * @param origin World-space surface entry point.
 * @param view Unit direction toward the eye.
 * @param normal Unit normal at the interface.
 * @param worldToClip Matrix used to draw the captured backdrop.
 * @param backdropUv Scale and offset of the captured region.
 * @param modelScale World-space units per local axis.
 * @param thickness Optical thickness before model scaling.
 * @param ior Green-wavelength IOR, or the single ray's IOR for nondispersive glass.
 * @param roughness Final surface roughness including the geometric normal derivative.
 * @param spread Half the chromatic IOR separation, zero when dispersion is disabled.
 * @param inverseDistance Reciprocal of the attenuation distance in world units.
 * @param volumeColor Transmittance at the attenuation distance.
 * @param attenuation Initial transmittance from the surface color and metallic fraction.
 * @return Incoming backdrop and attenuation after volume absorption.
 */
NxrTransmittedLight NxrTransmitBackdrop(
    NXR_BACKDROP_PARAMETERS float3 origin, float3 view, float3 normal, float4x4 worldToClip,
    float4 backdropUv, float3 modelScale, float thickness, float ior, float roughness,
    float spread, float inverseDistance, float3 volumeColor, float3 attenuation) {
    NxrTransmittedLight result;
    result.attenuation = attenuation;
    float2 size = NXR_BACKDROP_SIZE(0);
    bool uniformBackdrop = size.x == 1.0 && size.y == 1.0;
    // Every cubic tap addresses the same texel. Without absorption there is no need to
    // trace the optical ray, even when dispersion would otherwise require three samples.
    float4 uniformColor = float4(0.0);
    if (uniformBackdrop) {
        uniformColor = NXR_BACKDROP_SAMPLE(float2(0.5), 0.0);
        if (inverseDistance == 0.0) {
            result.incident = uniformColor;
            if (spread > 0.0) {
                result.incident.a = ((uniformColor.a + uniformColor.a) + uniformColor.a) *
                                    (1.0 / 3.0);
            }
            return result;
        }
    }
    float lodScale = log2(size.x) * roughness;
    if (spread > 0.0) {
        // A uniform backdrop still needs a separate distance for each absorbed wavelength.
        float3 indices = float3(max(1.0, ior - spread), ior, ior + spread);
        result.incident = float4(0.0);
        for (int channel = 0; channel < 3; ++channel) {
            float index = indices[channel];
            float3 ray = NxrVolumeRay(view, normal, index, thickness, modelScale);
            float mip = lodScale * clamp(2.0 * index - 2.0, 0.0, 1.0);
            float4 color = uniformBackdrop ? uniformColor : NxrVolumeBackdrop(
                NXR_BACKDROP_ARGUMENTS origin, ray, worldToClip, backdropUv, size, mip);
            float distance = length(ray) * inverseDistance;
            if (distance > 0.0) {
                result.attenuation[channel] *= pow(clamp(volumeColor[channel], 1e-6, 1.0), distance);
            }
            result.incident[channel] = color[channel];
            result.incident.a += color.a;
        }
        result.incident.a *= 1.0 / 3.0;
    } else {
        float3 ray = NxrVolumeRay(view, normal, ior, thickness, modelScale);
        float mip = lodScale * clamp(2.0 * ior - 2.0, 0.0, 1.0);
        result.incident = uniformBackdrop ? uniformColor : NxrVolumeBackdrop(
            NXR_BACKDROP_ARGUMENTS origin, ray, worldToClip, backdropUv, size, mip);
        result.attenuation *= NxrVolumeAbsorption(volumeColor, length(ray) * inverseDistance);
    }
    return result;
}
)shader";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_ADAPTER_TRANSMISSION_SHADING_H
