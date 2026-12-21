/**
 * @file transmission-shading.h
 * @brief Metal transmission shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_TRANSMISSION_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_TRANSMISSION_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate the optical path through a surface and sample its opaque backdrop.
 * @details Append after NxrUnit is defined. The backend supplies NXR_RENDER_BACKDROP_*
 * for texture operations, resource arguments and image row orientation.
 */
inline constexpr auto kMetalTransmissionShadingFunctions = R"metal(
#ifndef NXR_RENDER_VOLUME_PROJECT
#define NXR_RENDER_VOLUME_PROJECT(matrix, point) ((matrix) * (point))
#endif
#ifndef NXR_RENDER_VOLUME_VIEW
#define NXR_RENDER_VOLUME_VIEW(field) lighting.field
#endif
#ifndef NXR_RENDER_VOLUME_F2
#define NXR_RENDER_VOLUME_F2(value) float2(value)
#define NXR_RENDER_VOLUME_F3(value) float3(value)
#define NXR_RENDER_VOLUME_F4(value) float4(value)
#endif

/**
 * @brief Reconstruct one backdrop mip with a separable cubic B-spline.
 * @param uv Projected backdrop coordinates in the compositor's convention.
 * @param mip Integer backdrop level expressed as a floating-point value.
 * @return Filtered linear premultiplied RGBA.
 */
float4 NxrRefractionAtLevel(NXR_RENDER_BACKDROP_PARAMETERS float2 uv, float mip) {
    float2 extent = NXR_RENDER_BACKDROP_SIZE(mip);
    float2 pixel = clamp(uv, NXR_RENDER_VOLUME_F2(0.0), NXR_RENDER_VOLUME_F2(1.0)) * extent - 0.5;
    float2 cell = floor(pixel);
    float2 t = pixel - cell;
#ifdef NXR_RENDER_BACKDROP_COMBINE_DIVISIONS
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
    float4 lower = mix(NXR_RENDER_BACKDROP_SAMPLE(nearUV, mip),
                       NXR_RENDER_BACKDROP_SAMPLE(float2(farUV.x, nearUV.y), mip), farWeight.x);
    float4 upper = mix(NXR_RENDER_BACKDROP_SAMPLE(float2(nearUV.x, farUV.y), mip),
                       NXR_RENDER_BACKDROP_SAMPLE(farUV, mip), farWeight.x);
    return mix(lower, upper, farWeight.y);
}

/**
 * @brief Filter each integer mip before blending so the cubic footprint stays in texels.
 * @param uv Projected backdrop coordinates.
 * @param size Base extent of the nonuniform backdrop in texels.
 * @param mip Fractional level derived from material roughness and IOR.
 * @return Filtered linear premultiplied RGBA.
 */
float4 NxrRefractionSample(NXR_RENDER_BACKDROP_PARAMETERS float2 uv, float2 size, float mip) {
    float maximum = floor(log2(max(size.x, size.y)));
    float lod = min(mip, maximum);
    float level = floor(lod);
    float4 nearValue = NxrRefractionAtLevel(NXR_RENDER_BACKDROP_ARGUMENTS uv, level);
    // Integer requests can return without fetching the next level.
    if (lod == level) {
        return nearValue;
    }
    return mix(nearValue, NxrRefractionAtLevel(NXR_RENDER_BACKDROP_ARGUMENTS uv, level + 1.0), lod - level);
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

#define NXR_RENDER_GLASS_VIEW_PARAMETER constant Lighting& lighting,
#define NXR_RENDER_GLASS_VIEW_ARGUMENT lighting,
#define NXR_RENDER_GLASS_OUT thread float&

// Fit dN = curvature * dP on a locally spherical convex shell. Reject planes, ridges,
// perturbed normals and authored thicknesses inconsistent with the fitted diameter.
float NxrGlassCurvature(float3 p, float3 n, float diameter) {
    float3 px = NXR_RENDER_DX(p), py = NXR_RENDER_DY(p);
    float3 nx = NXR_RENDER_DX(n), ny = NXR_RENDER_DY(n);
    float norm = dot(px, px) + dot(py, py);
    float k = (dot(px, nx) + dot(py, ny)) / max(norm, 1e-12);
    float3 ex = nx - k * px, ey = ny - k * py;
    return abs(k * diameter - 2.0) < 0.35 &&
        dot(ex, ex) + dot(ey, ey) < 0.04 * k * k * norm ? k : 0.0;
}

// Intersect the internal ray with the opposite interface, then trace its outgoing direction
// to the nearest bounded backdrop. The in-glass segment alone contributes to absorption.
float3 NxrGlassProjection(NXR_RENDER_GLASS_VIEW_PARAMETER float3 origin, float3 n, float ior,
    float curvature, float3 ray, NXR_RENDER_GLASS_OUT opticalLength) {
    opticalLength = length(ray);
    if (curvature <= 0.0 || opticalLength <= 0.0) {
        return ray;
    }
    float3 inside = ray / opticalLength;
    float chord = -2.0 * dot(n, inside) / curvature;
    if (chord <= 0.0) {
        return ray;
    }
    float3 exitRay = chord * inside;
    float3 exitNormal = NxrUnit(n + curvature * exitRay);
    float3 outgoing = refract(inside, -exitNormal, ior);
    float3 exitPoint = origin + exitRay;
    float nearest = 1e20;
    for (int axis = 0; axis < 3; ++axis) {
        float4 lo = NXR_RENDER_VOLUME_VIEW(refractionMin)[axis];
        float3 hi = NXR_RENDER_VOLUME_VIEW(refractionMax)[axis].xyz;
        if (lo.w <= 0.0 || abs(outgoing[axis]) < 1e-5) {
            continue;
        }
        float t = ((lo[axis] + hi[axis]) * 0.5 - exitPoint[axis]) / outgoing[axis];
        if (t <= 0.0 || t >= nearest) {
            continue;
        }
        float3 hit = exitPoint + t * outgoing;
        int u = (axis + 1) % 3, v = (axis + 2) % 3;
        if (hit[u] >= lo[u] && hit[u] <= hi[u] && hit[v] >= lo[v] && hit[v] <= hi[v]) {
            nearest = t;
        }
    }
    if (nearest < 1e20) {
        opticalLength = chord;
        return exitRay + outgoing * nearest;
    }
    return ray;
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
float4 NxrVolumeBackdrop(NXR_RENDER_BACKDROP_PARAMETERS float3 origin, float3 ray, float4x4 worldToClip,
                         float4 backdropUv, float2 size, float mip) {
    float4 clip = NXR_RENDER_VOLUME_PROJECT(worldToClip, float4(origin + ray, 1.0));
    // A ray behind the eye has no valid projection. Use the visible entry point instead.
    if (clip.w <= 0.0) {
        clip = NXR_RENDER_VOLUME_PROJECT(worldToClip, float4(origin, 1.0));
    }
    float2 projected = clip.xy / clip.w * 0.5 + 0.5;
    return NxrRefractionSample(NXR_RENDER_BACKDROP_ARGUMENTS projected * backdropUv.xy + backdropUv.zw,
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
    return depth > 0.0 ? pow(clamp(color, NXR_RENDER_VOLUME_F3(1e-6), NXR_RENDER_VOLUME_F3(1.0)), NXR_RENDER_VOLUME_F3(depth))
                       : NXR_RENDER_VOLUME_F3(1.0);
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
 * @details Keep the optical path out of the inlined lighting loop. On Apple M4 the
 * compiler service can terminate while building the combined shadow, transmission
 * and clearcoat pipeline. A separate function retains all three material features.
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
__attribute__((noinline)) NxrTransmittedLight NxrTransmitBackdrop(
    NXR_RENDER_BACKDROP_PARAMETERS float3 origin, float3 view, float3 normal, NXR_RENDER_GLASS_VIEW_PARAMETER float4x4 worldToClip,
    float4 backdropUv, float3 modelScale, float thickness, float ior, float roughness,
    float spread, float inverseDistance, float3 volumeColor, float3 attenuation) {
    NxrTransmittedLight result;
    result.attenuation = attenuation;
    float2 size = NXR_RENDER_BACKDROP_SIZE(0);
    bool uniformBackdrop = size.x == 1.0 && size.y == 1.0;
    // Every cubic tap addresses the same texel. Without absorption there is no need to
    // trace the optical ray, even when dispersion would otherwise require three samples.
    float4 uniformColor = NXR_RENDER_VOLUME_F4(0.0);
    if (uniformBackdrop) {
        uniformColor = NXR_RENDER_BACKDROP_SAMPLE(NXR_RENDER_VOLUME_F2(0.5), 0.0);
        if (inverseDistance == 0.0) {
            result.incident = uniformColor;
            if (spread > 0.0) {
                result.incident.a = ((uniformColor.a + uniformColor.a) + uniformColor.a) *
                                    (1.0 / 3.0);
            }
            return result;
        }
    }
    float curvature = 0.0;
    if (!uniformBackdrop && NXR_RENDER_VOLUME_VIEW(refractionMax)[0].w > 0.0) {
        float diameter = thickness * (modelScale.x + modelScale.y + modelScale.z) / 3.0;
        // Unequal axis scales invalidate the spherical exit chord in world space.
        float shortest = min(modelScale.x, min(modelScale.y, modelScale.z));
        float longest = max(modelScale.x, max(modelScale.y, modelScale.z));
        float fitted = NxrGlassCurvature(origin, normal, diameter);
        curvature = shortest >= 0.95 * longest ? fitted : 0.0;
    }
    float lodScale = log2(size.x) * roughness;
    /*
     * In high quality, a rough interface spreads the transmitted lobe over
     * a cone with width proportional to GGX alpha. Select the coarser of
     * the existing footprint and this cone, preserving sharp glass at zero
     * roughness. The per-channel IOR below still cancels blur in matched media.
     */
    if (!uniformBackdrop && NXR_RENDER_VOLUME_VIEW(refractionMax)[0].w > 0.0) {
        float footprint = min(size.x, size.y) * roughness * roughness * 0.5;
        lodScale = max(lodScale, log2(max(1.0, footprint)));
    }
    if (spread > 0.0) {
        // A uniform backdrop still needs a separate distance for each absorbed wavelength.
        float3 indices = float3(max(1.0, ior - spread), ior, ior + spread);
        result.incident = NXR_RENDER_VOLUME_F4(0.0);
        for (int channel = 0; channel < 3; ++channel) {
            float index = indices[channel];
            float3 ray = NxrVolumeRay(view, normal, index, thickness, modelScale);
            float opticalLength;
            ray = NxrGlassProjection(NXR_RENDER_GLASS_VIEW_ARGUMENT origin, normal, index, curvature, ray, opticalLength);
            float mip = lodScale * clamp(2.0 * index - 2.0, 0.0, 1.0);
            float4 color = uniformBackdrop ? uniformColor : NxrVolumeBackdrop(
                NXR_RENDER_BACKDROP_ARGUMENTS origin, ray, worldToClip, backdropUv, size, mip);
            float distance = opticalLength * inverseDistance;
            if (distance > 0.0) {
                result.attenuation[channel] *= pow(clamp(volumeColor[channel], 1e-6, 1.0), distance);
            }
            result.incident[channel] = color[channel];
            result.incident.a += color.a;
        }
        result.incident.a *= 1.0 / 3.0;
    } else {
        float3 ray = NxrVolumeRay(view, normal, ior, thickness, modelScale);
        float opticalLength;
        ray = NxrGlassProjection(NXR_RENDER_GLASS_VIEW_ARGUMENT origin, normal, ior, curvature, ray, opticalLength);
        float mip = lodScale * clamp(2.0 * ior - 2.0, 0.0, 1.0);
        result.incident = uniformBackdrop ? uniformColor : NxrVolumeBackdrop(
            NXR_RENDER_BACKDROP_ARGUMENTS origin, ray, worldToClip, backdropUv, size, mip);
        result.attenuation *= NxrVolumeAbsorption(volumeColor, opticalLength * inverseDistance);
    }
    return result;
}

#undef NXR_RENDER_VOLUME_PROJECT
#undef NXR_RENDER_VOLUME_VIEW
#undef NXR_RENDER_VOLUME_F2
#undef NXR_RENDER_VOLUME_F3
#undef NXR_RENDER_VOLUME_F4
)metal";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_TRANSMISSION_SHADING_H
