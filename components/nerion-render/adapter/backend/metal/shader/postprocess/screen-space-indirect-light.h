/**
 * @file screen-space-indirect-light.h
 * @brief Metal diffuse screen-space ray gathering and depth/normal-guided upsampling.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_SCREEN_SPACE_INDIRECT_LIGHT_H
#define NXR_RENDER_ADAPTER_METAL_SCREEN_SPACE_INDIRECT_LIGHT_H

namespace XOS::Nerion::Detail {

/**
 * @brief Trace opaque incident radiance at half resolution, then add it at full resolution.
 */
inline constexpr auto metalScreenSpaceIndirectLight = R"msl(
struct IndirectLightUniforms {
    float4x4 worldToClip;
    float4x4 clipToWorld;
    float4 trace;   // Near plane, far plane, radius, thickness.
    float4 resolve; // Strength, projected pixel scale, gather downsampling, denoise axis.
    float4 projection; // X selects orthographic projection, Z enables extra diffuse returns.
};

// Use the same full-resolution pixel for the gather and its upsampling guides.
uint2 DiffuseGuidePixel(uint2 pixel, uint2 extent, uint stride) {
    return min(pixel * stride + stride / 2u, extent - 1u);
}

// Stable per-cell rotation avoids visible repeating stripes on flat surfaces.
float DiffusePhase(uint2 cell) {
    uint hash = cell.x * 1597334677u ^ cell.y * 3812015801u;
    hash = (hash ^ (hash >> 16u)) * 2246822519u;
    return float((hash ^ (hash >> 13u)) & 65535u) * (1.0 / 65536.0);
}

// Track one ray in projected space, where device depth is linear along the segment.
float3 IndirectTrace(float4 start, float3 direction, constant IndirectLightUniforms& view,
    texture2d<float> color, depth2d<float> depth, texture2d<float> surface,
    texture2d<float> diffuse, float2 extent, thread float& missing) {
    constexpr sampler point(address::clamp_to_edge, filter::nearest);
    const float4 delta = view.worldToClip * float4(direction, 0.0);
    const bool orthographic = view.projection.x > 0.0;
    const float distance = ScreenTraceLength(start, delta, view.trace, orthographic);
    if (distance <= 0.0) {
        return float3(0.0);
    }
    const float4 finish = start + delta * distance;
    const float3 first = ScreenProject(start);
    const float3 projected = ScreenProject(finish) - first;
    const float2 boundary = select(float2(0.0), float2(1.0), projected.xy > 0.0);
    const float2 limits = select(float2(1.0), (boundary - first.xy) / projected.xy,
        abs(projected.xy) > 1e-6);
    const float end = clamp(min(limits.x, limits.y), 0.0, 1.0);
    const float span = max(abs(projected.x) * extent.x, abs(projected.y) * extent.y);
    if (span * end < 2.0) {
        return float3(0.0);
    }

    // Spend the most depth reads near the receiving surface and skip its first pixel.
    const float skip = 1.25 / span;
    const bool relay = view.projection.z > 0.0;
    const uint steps = uint(clamp(ceil(span * end * 0.5), 2.0, relay ? 12.0 : 8.0));
    float previous = skip;
    const float3 initial = first + projected * skip;
    bool inFront = initial.z < depth.sample(point, initial.xy, level(0));
    for (uint step = 1; step <= steps; ++step) {
        const float fraction = float(step) / float(steps);
        const float t = mix(skip, end, fraction * (0.35 + 0.65 * fraction));
        const float3 p = first + projected * t;
        const float stored = depth.sample(point, p.xy, level(0));
        if (inFront && p.z >= stored && stored < 1.0) {
            float low = previous;
            float high = t;
            for (uint refinement = 0; refinement < (relay ? 6u : 3u); ++refinement) {
                const float mid = (low + high) * 0.5;
                const float3 q = first + projected * mid;
                if (q.z < depth.sample(point, q.xy, level(0))) {
                    low = mid;
                } else {
                    high = mid;
                }
            }
            const float3 hit = first + projected * high;
            const float hitDepth = depth.sample(point, hit.xy, level(0));
            const float thick = ScreenEyeDepth(hit.z, view.trace, orthographic) - ScreenEyeDepth(hitDepth, view.trace, orthographic);
            if (hitDepth < 1.0 && thick >= 0.0 && thick < view.trace.w) {
                const uint2 pixel = min(uint2(hit.xy * extent), uint2(extent) - 1u);
                const float4 source = surface.read(pixel);
                // The direct emissive integral already accounts for this surface.
                if (source.w < 0.0) {
                    return float3(0.0);
                }
                /*
                 * The camera sees a view-dependent highlight on a pure conductor.
                 * It cannot supply diffuse outgoing radiance along this bounce.
                 * Keep unlit and directly integrated emissive sources independent.
                 */
                const float3 albedo = diffuse.read(pixel).rgb;
                if (dot(source.xyz, source.xyz) > 0.5 && NxrMaxComponent(albedo) <= 0.001) {
                    return float3(0.0);
                }
                const float3 normal = source.xyz;
                // Lit surfaces emit toward the incident ray. Basic draws contribute their visible color.
                const float facing = dot(normal, normal) > 0.5
                    ? smoothstep(0.0, 0.22, dot(normal, -direction)) : 1.0;
                const float2 border = min(hit.xy, 1.0 - hit.xy);
                const float edge = smoothstep(0.0, 0.035, min(border.x, border.y));
                const float travel = distance * high * start.w / mix(finish.w, start.w, high);
                const float falloff = 1.0 - smoothstep(view.trace.z * 0.5, view.trace.z, travel);
                const float confidence = 1.0 - smoothstep(view.trace.w * 0.2, view.trace.w, thick);
                /*
                 * For glossy conductors the guide can still contain a small
                 * multiple-scattering residual. Fade its camera-dependent
                 * reflection continuously, retaining rough and unlit surfaces.
                 */
                float transfer = dot(source.xyz, source.xyz) > 0.5 ?
                    max(smoothstep(0.0, 0.15, NxrMaxComponent(albedo)), smoothstep(0.25, 0.6, source.w)) : 1.0;
                /*
                 * Approximate the next two returns with the local diffuse reflectance.
                 * Truncating after rho squared bounds the gain even for white surfaces.
                 * Unlit hits and the separate emissive integral keep their original energy.
                 */
                const float3 rho = relay && dot(normal, normal) > 0.5 ? saturate(albedo) : float3(0.0);
                return max(color.read(pixel).rgb, float3(0.0)) * (1.0 + rho * (1.0 + rho))
                    * (transfer * facing * edge * falloff * confidence);
            }
        }
        inFront = p.z < stored;
        previous = t;
    }
    /*
     * Only a miss truncated by the viewport lacks information. Convert
     * the projected fraction back to travel in world units. Full-length
     * misses and known blockers still contribute their full sample weight.
     */
    if (relay && end < 1.0) {
        const float observed = distance * end * start.w / mix(finish.w, start.w, end);
        missing += 1.0 - smoothstep(0.0, view.trace.z, observed);
    }
    return float3(0.0);
}

fragment float4 IndirectLightGatherFragment(Varying in [[stage_in]],
    constant IndirectLightUniforms& view [[buffer(0)]],
    constant float4* emitters [[buffer(1)]],
    texture2d<float> color [[texture(0)]], depth2d<float> depth [[texture(1)]],
    texture2d<float> surface [[texture(2)]], texture2d<float> diffuse [[texture(3)]]) {
    const uint2 extent = uint2(color.get_width(), color.get_height());
    const uint2 cell = uint2(in.position.xy);
    const uint2 pixel = DiffuseGuidePixel(cell, extent, uint(view.resolve.z));
    const float deviceDepth = depth.read(pixel);
    if (deviceDepth >= 1.0 || NxrMaxComponent(diffuse.read(pixel).rgb) <= 0.001) {
        return float4(0.0);
    }
    const float3 normal = NxrUnit(surface.read(pixel).xyz);
    const float2 uv = (float2(pixel) + 0.5) / float2(extent);
    const float2 ndc = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float4 world = view.clipToWorld * float4(ndc, deviceDepth, 1.0);
    const float bias = min(view.trace.w * 0.12, 0.03);
    const float3 position = world.xyz / world.w;
    const float4 start = view.worldToClip * float4(position + normal * bias, 1.0);
    const float3 up = abs(normal.y) < 0.96 ? float3(0, 1, 0) : float3(1, 0, 0);
    const float3 tangent = NxrUnit(cross(up, normal));
    const float3 bitangent = cross(normal, tangent);

    // Cosine-weighted strata integrate outgoing Lambertian radiance by averaging.
    constexpr uint rays = 6;
    const float phase = DiffusePhase(cell) + view.projection.y;
    float3 incoming(0.0);
    float missing = 0.0;
    for (uint ray = 0; ray < rays; ++ray) {
        const float r2 = (float(ray) + 0.5) / float(rays);
        const float angle = (float(ray) * 0.61803399 + phase) * 6.28318531;
        const float3 direction = (tangent * cos(angle) + bitangent * sin(angle)) * sqrt(r2)
            + normal * sqrt(1.0 - r2);
        incoming += IndirectTrace(start, direction, view, color, depth, surface, diffuse, float2(extent), missing);
    }
    /*
     * In rooms without ambient fill, estimate half of the missing solid
     * angle from the visible strata. Bound the gain at two and fade it
     * near the viewport edge where the surviving directions are biased.
     * World emitters are integrated separately and never renormalized.
     */
    const float2 margin = min(uv, 1.0 - uv);
    const float support = 0.5 * smoothstep(0.0, 0.125, min(margin.x, margin.y));
    return float4(incoming / (float(rays) - support * missing) + EmissiveIrradiance(position, normal, view.trace.z, emitters),
        1.0);
}

// Reduce ray variance in gather space, with a wider kernel than the final upsample.
fragment float4 IndirectLightFilterFragment(Varying in [[stage_in]],
    constant IndirectLightUniforms& view [[buffer(0)]],
    texture2d<float> bounce [[texture(0)]], depth2d<float> depth [[texture(1)]],
    texture2d<float> surface [[texture(2)]]) {
    const uint2 cell = uint2(in.position.xy);
    if (bounce.read(cell).a == 0.0) {
        return float4(0.0);
    }
    const int2 axis = view.resolve.w == 0.0 ? int2(1, 0) : int2(0, 1);
    const int2 last = int2(bounce.get_width() - 1u, bounce.get_height() - 1u);
    const uint2 extent = uint2(surface.get_width(), surface.get_height());
    const uint stride = uint(view.resolve.z);
    const uint2 pixel = DiffuseGuidePixel(cell, extent, stride);
    const bool orthographic = view.projection.x > 0.0;
    const float z = ScreenEyeDepth(depth.read(pixel), view.trace, orthographic);
    const float3 normal = NxrUnit(surface.read(pixel).xyz);
    float4 filtered(0.0);
    for (int tap = -4; tap <= 4; ++tap) {
        const int2 neighbor = int2(cell) + tap * axis;
        if (any(neighbor < 0) || any(neighbor > last)) {
            continue;
        }
        const uint2 q = uint2(neighbor);
        const float4 value = bounce.read(q);
        if (value.a == 0.0) {
            continue;
        }
        const uint2 guide = DiffuseGuidePixel(q, extent, stride);
        const float guideZ = ScreenEyeDepth(depth.read(guide), view.trace, orthographic);
        const float orientation = dot(normal, NxrUnit(surface.read(guide).xyz));
        const float depthWeight = 1.0 - smoothstep(0.0, 0.04 + 0.035 * z, abs(z - guideZ));
        const float spatial = 1.0 - 0.16 * float(abs(tap));
        const float weight = smoothstep(0.85, 1.0, orientation) * depthWeight * value.a * spatial;
        filtered += float4(value.rgb, 1.0) * weight;
    }
    return float4(filtered.rgb / max(filtered.a, 0.05), 1.0);
}

// Upsample either diffuse radiance or obscurance without mixing across silhouettes.
float3 FilterScreenDiffuse(uint2 pixel, constant IndirectLightUniforms& view,
    texture2d<float> bounce, depth2d<float> depth, texture2d<float> surface) {
    const uint2 extent = uint2(surface.get_width(), surface.get_height());
    const uint stride = uint(view.resolve.z);
    // The temporal atlas places receiver data beyond the diffuse portion of the image.
    const uint2 stored = uint2(bounce.get_width(), bounce.get_height());
    const int2 last = int2(min((extent + stride - 1u) / stride, stored)) - 1;
    const float2 coordinate = (float2(pixel) - float(stride / 2u)) / float(stride);
    const int2 first = int2(floor(coordinate));
    const float2 fraction = fract(coordinate);
    const float3 normal = NxrUnit(surface.read(pixel).xyz);
    const bool orthographic = view.projection.x > 0.0;
    const float z = ScreenEyeDepth(depth.read(pixel), view.trace, orthographic);
    float3 incident(0.0);
    float sum = 0.0;
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            const float2 spatial = select(1.0 - fraction, fraction, bool2(x != 0, y != 0));
            if (spatial.x == 0.0 || spatial.y == 0.0) {
                continue;
            }
            const uint2 cell = uint2(clamp(first + int2(x, y), int2(0), last));
            const float4 sample = bounce.read(cell);
            if (sample.a == 0.0) {
                continue;
            }
            const uint2 guide = DiffuseGuidePixel(cell, extent, stride);
            const float guideZ = ScreenEyeDepth(depth.read(guide), view.trace, orthographic);
            const float alignment = dot(normal, NxrUnit(surface.read(guide).xyz));
            const float depthWeight = 1.0 - smoothstep(0.0, 0.045 + 0.03 * z, abs(z - guideZ));
            const float weight = smoothstep(0.8, 1.0, alignment) * depthWeight * spatial.x * spatial.y;
            incident += sample.rgb * weight;
            sum += weight;
        }
    }
    return incident / max(sum, 0.05);
}

fragment float4 IndirectLightResolveFragment(Varying in [[stage_in]],
    constant IndirectLightUniforms& view [[buffer(0)]],
    texture2d<float> bounce [[texture(0)]], depth2d<float> depth [[texture(1)]],
    texture2d<float> surface [[texture(2)]], texture2d<float> diffuse [[texture(3)]]) {
    const uint2 pixel = uint2(in.position.xy);
    const float3 response = diffuse.read(pixel).rgb;
    if (NxrMaxComponent(response) <= 0.001) {
        return float4(0.0);
    }
    // Add RGB in linear space. The render pipeline keeps the loaded view's alpha.
    return float4(response * FilterScreenDiffuse(pixel, view, bounce, depth, surface) *
        view.resolve.x, 0.0);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
