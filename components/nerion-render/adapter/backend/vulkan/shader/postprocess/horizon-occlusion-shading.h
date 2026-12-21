/**
 * @file horizon-occlusion-shading.h
 * @brief Vulkan horizon occlusion shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_HORIZON_OCCLUSION_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_HORIZON_OCCLUSION_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Shared four-slice horizon gather in top-down raster coordinates.
 * @details The caller supplies top-left depth access and types via the backend shader prelude.
 * @see Jimenez et al., Practical Realtime Strategies for Accurate Indirect Occlusion, 2016.
 */
inline constexpr auto kVulkanHorizonOcclusionShading = R"glsl(
#ifndef NXR_RENDER_AO_WORLD_TRANSFORM
#define NXR_RENDER_AO_WORLD_TRANSFORM(matrix, point) ((matrix) * (point))
#define NXR_RENDER_AO_COLUMN(matrix, index) ((matrix)[index].xyz)
#endif
#ifndef NXR_RENDER_AO_LOOP
#define NXR_RENDER_AO_LOOP
#endif

// Reconstruct at a pixel center using the backend-independent zero-to-one clip depth.
float3 NxrAoWorld(int2 pixel, float depth, int2 extent, float4x4 clipToWorld) {
    float2 uv = (float2(pixel) + 0.5) / float2(extent);
    float4 clipPoint = float4(uv * float2(2, -2) + float2(-1, 1), depth, 1);
    float4 world = NXR_RENDER_AO_WORLD_TRANSFORM(clipToWorld, clipPoint);
    return world.xyz / world.w;
}

// Integrate (N dot ray) * sin(theta) over a slice from the eye to the given horizon.
// The sine is the solid-angle Jacobian. Omitting it underweights contacts on side walls.
float NxrAoArc(float angle, float cosine, float alongEye, float alongSlice) {
    float sine = sqrt(max(0.0, 1.0 - cosine * cosine));
    return 0.5 * (alongEye * sine * sine + alongSlice * (angle - sine * cosine));
}

// Gather four evenly spaced slices at the reduced grid resolution. Each side retains its nearest
// angular horizon, then contributes the blocked solid angle to the weighted integral.
float NxrHorizonObscurance(int2 pixel, int2 cell, int2 extent, float3 center, float3 normal,
    float4x4 clipToWorld, float radius, float radiusPixels, float bias NXR_RENDER_AO_DEPTH_INPUT) {
    float3 right = NXR_RENDER_AO_COLUMN(clipToWorld, 0) / float(extent.x);
    float3 up = NXR_RENDER_AO_COLUMN(clipToWorld, 1) / float(extent.y);
    float3 eyeVector = NxrAoWorld(pixel, 0.0, extent, clipToWorld) - center;
    float3 eye = dot(eyeVector, eyeVector) > 1e-10
        ? normalize(eyeVector) : normalize(cross(right, up));
    const float4 cosines = float4(0.99518473, 0.95694034, 0.88192126, 0.77301045);
    const float4 sines = float4(0.09801714, 0.29028468, 0.47139674, 0.63439328);
    // Interleave azimuths and radial positions so the bilateral filter sees four strata.
    int phase = (cell.x & 1) + 2 * (cell.y & 1);
    float2 axis = float2(cosines[phase], sines[phase]);
    float sum = 0.0;
    float total = 0.0;
    float inverseRadiusSquared = 1.0 / (radius * radius);
    float alongEye = max(dot(normal, eye), 0.0);
    NXR_RENDER_AO_LOOP
    for (int slice = 0; slice < 4; ++slice) {
        float3 plane = axis.x * right - axis.y * up;
        float3 tangent = normalize(plane - eye * dot(plane, eye));
        float alongSlice = dot(normal, tangent);
        for (int side = 0; side < 2; ++side) {
            float sign = side == 0 ? 1.0 : -1.0;
            float lateral = sign * alongSlice;
            float projected = sqrt(alongEye * alongEye + lateral * lateral);
            if (projected < 1e-5) {
                continue;
            }
            // Start at the receiver tangent; an empty slice therefore stays exactly open.
            float limitCos = -lateral / projected;
            float horizon = limitCos;
            NXR_RENDER_AO_LOOP
            for (int tap = 0; tap < 8; ++tap) {
                float radial = (float(tap) + 0.65 + 0.1 * float(phase)) * 0.125;
                int2 q = pixel + int2(round(axis * sign * (1.0 + radiusPixels * radial * radial)));
                if (NXR_RENDER_AO_OUTSIDE(q, extent) || NXR_RENDER_AO_SAME(q, pixel)) {
                    continue;
                }
                float depth = NXR_RENDER_AO_READ_DEPTH(q);
                if (depth >= 1.0) {
                    continue;
                }
                float3 delta = NxrAoWorld(q, depth, extent, clipToWorld) - center;
                float distanceSq = dot(delta, delta);
                float range = distanceSq * inverseRadiusSquared;
                if (range >= 1.0 || distanceSq < 1e-10) {
                    continue;
                }
                // Respect the configured world-space separation on both sides of the slice.
                if (dot(delta, normal) <= bias) {
                    continue;
                }
                float candidate = dot(delta, eye) / sqrt(distanceSq);
                /*
                 * Distant silhouettes cover less of the incident hemisphere.
                 * Fade their angular contribution across the search disk so
                 * a curved blocker cannot imprint a second hard contact ring.
                 */
                horizon = max(horizon, mix(candidate, limitCos, smoothstep(0.10, 1.0, range)));
            }
            float limit = acos(clamp(limitCos, -1.0, 1.0));
            float openArc = NxrAoArc(limit, limitCos, alongEye, lateral);
            total += openArc;
            if (horizon > limitCos) {
                float h = clamp(horizon, -1.0, 1.0);
                sum += openArc - NxrAoArc(acos(h), h, alongEye, lateral);
            }
        }
        axis = 0.70710678 * float2(axis.x - axis.y, axis.x + axis.y);
    }
    return clamp(sum / max(total, 0.001), 0.0, 1.0);
}
)glsl";

/**
 * @brief Reconstruct the high-quality AO field on each individual receiver surface.
 * @details The world-space footprint shrinks on distant surfaces. Plane and radius tests
 * reject disconnected layers, and normal weights retain creases without extra attachments.
 */
inline constexpr auto kVulkanHorizonOcclusionFilter = R"glsl(
float4 NxrAoFilter(int2 cell, int2 extent, int stride, float radius, float radiusPixels,
    float4x4 clipToWorld NXR_RENDER_AO_FILTER_TEXTURES) {
    int2 grid = (extent + stride - 1) / stride;
    int2 pixel = min(cell * stride + stride / 2, extent - 1);
    float4 base = NXR_RENDER_AO_VALUE(cell);
    if (base.a == 0.0) {
        return base;
    }
    float3 normal = NXR_RENDER_AO_NORMAL(pixel);
    float3 center = NxrAoWorld(pixel, NXR_RENDER_AO_READ_DEPTH(pixel), extent, clipToWorld);
    // Keep a contiguous kernel even in the foreground, where spreading a sparse grid
    // across the contact shadow can imprint its sampling pattern on grazing surfaces.
    /*
     * Limit the footprint at grazing angles. Each guide cell there represents
     * a larger patch of the receiver and a wide filter erases contact detail.
     */
    float3 toEye = NxrAoWorld(pixel, 0.0, extent, clipToWorld) - center;
    float cosine = abs(dot(normal, toEye)) / sqrt(max(dot(toEye, toEye), 1e-10));
    float width = clamp(0.12 * radiusPixels / float(stride), 1.0, 2.7) *
        sqrt(clamp(cosine, 0.25, 1.0));
    float falloff = -0.72134752 / (width * width);
    float sum = base.r;
    float total = 1.0;
    NXR_RENDER_AO_LOOP
    for (int y = -3; y <= 3; ++y) {
        NXR_RENDER_AO_LOOP
        for (int x = -3; x <= 3; ++x) {
            if (x == 0 && y == 0) {
                continue;
            }
            int2 q = cell + int2(x, y);
            if (NXR_RENDER_AO_OUTSIDE(q, grid)) {
                continue;
            }
            float4 sampleValue = NXR_RENDER_AO_VALUE(q);
            if (sampleValue.a == 0.0) {
                continue;
            }
            int2 guide = min(q * stride + stride / 2, extent - 1);
            float3 otherN = NXR_RENDER_AO_NORMAL(guide);
            float3 offset = (NxrAoWorld(guide, NXR_RENDER_AO_READ_DEPTH(guide), extent, clipToWorld)
                              - center) / radius;
            // Both tangent planes must agree; a slanted wall may span a large depth range.
            float separation = max(abs(dot(offset, normal)), abs(dot(offset, otherN)));
            float weight = exp2(falloff * float(x * x + y * y))
                * (1.0 - smoothstep(0.012, 0.075, separation))
                * (1.0 - smoothstep(0.08, 0.25, dot(offset, offset)))
                * smoothstep(0.75, 0.98, dot(normal, otherN));
            total += weight;
            sum += weight * sampleValue.r;
        }
    }
    return float4(sum / total, 0.0, 0.0, 1.0);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_HORIZON_OCCLUSION_SHADING_H
