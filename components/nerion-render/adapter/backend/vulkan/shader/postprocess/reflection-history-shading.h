/**
 * @file reflection-history-shading.h
 * @brief Vulkan reflection history shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_REFLECTION_HISTORY_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_REFLECTION_HISTORY_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Reproject only current hits and preserve full-resolution receiver edges on resolve.
 */
inline constexpr auto kVulkanReflectionHistoryShading = R"glsl(
#ifndef NXR_RENDER_REFLECTION_XFORM
#define NXR_RENDER_REFLECTION_XFORM(matrix, position) ((matrix) * (position))
#endif

#ifndef NXR_RENDER_SSR_COMPOSITE
/**
 * @brief Require a resolved depth gap after skipping the receiver's footprint.
 * @param rayDepth Projected device depth of the ray at the initial sample.
 * @param surfaceDepth Sampled device depth at the same location.
 * @return True when the ray is measurably in front of the sampled surface.
 */
bool NxrReflectionSeedInFront(float rayDepth, float surfaceDepth) {
    /*
     * Reconstruction, projection and depth interpolation can disagree by a few
     * FP32 steps on the receiver itself. Reserve four unit-depth epsilons for the
     * seed so a grazing self-crossing cannot consume the first real reflection.
     */
    const float seedDepthTolerance = 4.76837158203125e-7;
    return rayDepth < surfaceDepth - seedDepthTolerance;
}
#endif

int2 NxrReflectionGrid(int2 extent, int stride) {
    return (extent + stride - 1) / stride;
}

int2 NxrReflectionGuidePixel(int2 cell, int2 extent, int stride) {
    return min(cell * stride + stride / 2, extent - 1);
}

float3 NxrReflectionPosition(int2 pixel, int2 extent, float depth, float4x4 inverseClip) {
    float2 uv = (float2(pixel) + 0.5) / float2(extent);
    float2 ndc = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float4 world = NXR_RENDER_REFLECTION_XFORM(inverseClip, float4(ndc, depth, 1.0));
    return world.xyz / world.w;
}

float4 NxrReflectionReceiver(float3 position, float3 normal, float3 eye, float depth) {
    float plane = dot(normal, position - eye);
    return depth < 1.0 && abs(plane) < 65504.0 ? float4(normal, plane) : float4(0.0, 0.0, 0.0, 0.0);
}

float NxrReflectionSimilarity(float3 normal, float3 positionFromEye, float4 guide) {
    float tolerance = clamp(0.003 * length(positionFromEye), 0.006, 0.05);
    float difference = abs(dot(guide.xyz, positionFromEye) - guide.w);
    return smoothstep(0.9, 0.985, dot(normal, guide.xyz)) *
        (1.0 - smoothstep(tolerance, 2.0 * tolerance, difference));
}

float NxrReflectionPeak(float3 value) {
    return max(value.x, max(value.y, value.z));
}

/**
 * @brief Match the reconstruction footprint to the sampled GGX distribution.
 * @param roughness Perceptual material roughness.
 * @param traceSurfaces Whether the trace covers offscreen lit surfaces.
 * @return Spatial and temporal filter spread, zero for sharp mirrors.
 */
float NxrReflectionSpread(float roughness, bool traceSurfaces) {
    /*
     * Match the onset of the GGX sampling cone. A screen-only mirror traces
     * a single direction until 0.20, so filtering it earlier smears sharp hits.
     */
    return traceSurfaces ? smoothstep(0.06, 0.34, roughness)
                         : smoothstep(0.20, 0.40, roughness);
}

float3 NxrStableReflection(NXR_RENDER_REFLECTION_ATLAS_PARAMETER float3 current, float travel,
    float maxDistance, float3 origin, float3 normal, float4x4 previousProjection,
    float4 previousEyeWeight, int2 extent, int stride, float lobeSpread) {
    if (previousEyeWeight.w <= 0.0) {
        return current;
    }
    float4 clip = NXR_RENDER_REFLECTION_XFORM(previousProjection, float4(origin, 1.0));
    if (!(clip.w > 0.0 && clip.z >= 0.0 && clip.z <= clip.w)) {
        return current;
    }
    float2 uv = clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
    float2 edge = min(uv, 1.0 - uv);
    if (min(edge.x, edge.y) <= 0.0) {
        return current;
    }

    int2 size = NxrReflectionGrid(extent, stride);
    float2 coordinate = (uv * float2(extent) - (0.5 + float(stride / 2))) / float(stride);
    int2 first = int2(floor(coordinate));
    float2 fraction = fract(coordinate);
    float3 relative = origin - previousEyeWeight.xyz;
    float4 gathered = float4(0.0, 0.0, 0.0, 0.0);
    // A current reflected hit is required before this function is called. Check its distance
    // against each historical hit in addition to testing the reprojected receiver geometry.
    // Different rough directions can reach the same reflector at different distances.
    /*
     * A stationary broad lobe can alternate between the near floor and the far
     * wall at one receiver. Compare their integrated radiance over time. Motion
     * resets the spread to zero and restores strict mirror distance rejection.
     */
    float tolerance = mix(max(0.045, travel * 0.045) / maxDistance, 1.0, lobeSpread);
    float encoded = 1.0 + travel / maxDistance;
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            int2 candidate = first + int2(x, y);
            float2 outside = float2(candidate - clamp(candidate, int2(0, 0), size - 1));
            if (dot(outside, outside) > 0.0) {
                continue;
            }
            float weight = (x == 0 ? 1.0 - fraction.x : fraction.x) *
                (y == 0 ? 1.0 - fraction.y : fraction.y);
            if (weight <= 0.0) {
                continue;
            }
            float4 history = NXR_RENDER_REFLECTION_ATLAS(candidate, size);
            if (history.a < 1.0) {
                continue;
            }
            float difference = abs(history.a - encoded);
            float radius = max(tolerance, 0.002);
            weight *= 1.0 - smoothstep(radius, 2.0 * radius, difference);
            if (weight > 0.0) {
                float4 guide = NXR_RENDER_REFLECTION_ATLAS(candidate + int2(size.x, 0), size);
                weight *= NxrReflectionSimilarity(normal, relative, guide);
                gathered += float4(history.rgb, 1.0) * weight;
            }
        }
    }
    if (gathered.a <= 1e-4) {
        return current;
    }
    // The current signed correction limits old highlights when the reflected material changes.
    float3 allowance = mix(0.5, 1.0, lobeSpread) * abs(current) + mix(0.004, 0.06, lobeSpread);
    float3 stable = clamp(gathered.rgb / gathered.a, current - allowance, current + allowance);
    return mix(current, stable, min(gathered.a, 1.0) * previousEyeWeight.w);
}

float4 NxrReflectionResolveTap(NXR_RENDER_REFLECTION_COMPOSITE_PARAMETERS int2 candidate, int2 size,
    int2 extent, int stride, float3 normal, float3 relative, float roughness, float3 response,
    float weight) {
    float4 guide = NXR_RENDER_REFLECTION_ATLAS(candidate + int2(size.x, 0), size);
    weight *= NxrReflectionSimilarity(normal, relative, guide);
    if (weight <= 0.0) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    int2 source = NxrReflectionGuidePixel(candidate, extent, stride);
    float roughnessGap = abs(roughness - abs(NXR_RENDER_REFLECTION_SURFACE(source, extent).w));
    float responseGap = NxrReflectionPeak(abs(response - NXR_RENDER_REFLECTION_RESPONSE(source, extent)));
    weight *= (1.0 - smoothstep(0.035, 0.14, roughnessGap)) *
        (1.0 - smoothstep(0.025, 0.15, responseGap));
    return float4(NXR_RENDER_REFLECTION_ATLAS(candidate, size).rgb, 1.0) * weight;
}

float3 NxrReconstructReflection(NXR_RENDER_REFLECTION_COMPOSITE_PARAMETERS int2 pixel, int2 extent,
    int stride, float3 position, float3 normal, float3 eye, float roughness, float3 response,
    bool prefilterRoughReflections, bool traceSurfaces) {
    int2 size = NxrReflectionGrid(extent, stride);
    // The rough lobe shares its angular strata with neighboring trace cells. Widen their
    // reconstruction as the lobe expands, while smooth mirrors retain a bilinear footprint.
    float spread = prefilterRoughReflections ? NxrReflectionSpread(roughness, traceSurfaces) : 0.0;
    bool broad = spread > 0.0;
    if (stride == 1 && !broad) {
        return NXR_RENDER_REFLECTION_ATLAS(pixel, size).rgb;
    }
    float3 relative = position - eye;
    float2 coordinate = (float2(pixel) - float(stride / 2)) / float(stride);
    /*
     * Bound the footprint to five cells per axis. Keep narrow lobes close to
     * the bilinear reconstruction so their highlights retain sharp contours.
     */
    float radius = 1.0 + 1.5 * spread;
    int margin = broad ? int(ceil(radius - 0.5)) - 1 : 0;
    int taps = broad ? 3 + 2 * margin : 2;
    int inset = broad ? 1 + margin : 0;
    int2 first = int2(floor(coordinate + (broad ? 0.5 : 0.0))) - int2(inset, inset);
    float inverseRadius = 1.0 / radius;
    float4 gathered = float4(0.0, 0.0, 0.0, 0.0);
    // Keep neighbors contiguous to avoid repeating a reflected silhouette. A compatible miss
    // carries zero correction so the lobe can transition smoothly back to the environment.
    for (int y = 0; y < taps; ++y) {
        for (int x = 0; x < taps; ++x) {
            int2 candidate = first + int2(x, y);
            float2 offset = (float2(candidate) - coordinate) * inverseRadius;
            float2 tent = max(1.0 - abs(offset), float2(0.0, 0.0));
            /*
             * A radial kernel vanishes smoothly at its support boundary. The
             * receiver plane, normal and material checks still reject adjacent
             * objects before loading their reflected radiance.
             */
            float radial = max(0.0, 1.0 - dot(offset, offset));
            float weight = mix(tent.x * tent.y, radial * radial, spread);
            if (weight > 0.0) {
                candidate = clamp(candidate, int2(0, 0), size - 1);
                gathered += NxrReflectionResolveTap(NXR_RENDER_REFLECTION_COMPOSITE_ARGUMENTS
                    candidate, size, extent, stride, normal, relative, roughness, response, weight);
            }
        }
    }
    // Fade a weak footprint instead of magnifying a lone compatible sample at an edge.
    return gathered.rgb / max(gathered.a, 0.15);
}
)glsl";

/**
 * @brief Map common integer pixels and packed material responses onto GLSL bindings.
 */
inline constexpr auto kVulkanReflectionHistoryInputs = R"glsl(
#define int2 ivec2
#define float4x4 mat4
#define NXR_RENDER_REFLECTION_ATLAS_PARAMETER
#define NXR_RENDER_REFLECTION_COMPOSITE_PARAMETERS
#define NXR_RENDER_REFLECTION_COMPOSITE_ARGUMENTS
#define NXR_RENDER_REFLECTION_ATLAS(p, size) texelFetch(previousImage, NativePixel(p, size), 0)
#define NXR_RENDER_REFLECTION_SURFACE(p, size) texelFetch(normalImage, NativePixel(p, size), 0)
#define NXR_RENDER_REFLECTION_RESPONSE(p, size) NxrScreenSpecular(texelFetch(responseImage, NativePixel(p, size), 0))
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_REFLECTION_HISTORY_SHADING_H
