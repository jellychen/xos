/**
 * @file emissive-light-shader.h
 * @brief World-space diffuse form factors and scene visibility for emissive triangles.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_EMISSIVE_LIGHT_SHADER_H
#define NXR_RENDER_ADAPTER_METAL_EMISSIVE_LIGHT_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Integrate a spherical polygon clipped against the receiver's hemisphere.
 */
inline constexpr auto metalEmissiveLight = R"msl(
float3 EmissiveEdge(float3 a, float3 b) {
    const float3 edge = cross(a, b);
    const float sine = length(edge);
    return edge * (atan2(sine, dot(a, b)) / max(sine, 1e-7));
}

float EmissiveFormFactor(float3 a, float3 b, float3 c, float3 normal) {
    // Clip inscribed directions before normalizing, so lights can cross the receiver's horizon.
    const float3 input[] = {a, b, c};
    float3 polygon[4];
    uint count = 0;
    float3 previous = c;
    float previousHeight = dot(previous, normal);
    for (uint i = 0; i < 3; ++i) {
        const float3 current = input[i];
        const float height = dot(current, normal);
        if ((height > 0.0) != (previousHeight > 0.0)) {
            polygon[count++] = NxrUnit(mix(previous, current, previousHeight / (previousHeight - height)));
        }
        if (height > 0.0) {
            polygon[count++] = NxrUnit(current);
        }
        previous = current;
        previousHeight = height;
    }
    if (count < 3u) {
        return 0.0;
    }
    float3 sum(0.0);
    for (uint i = 0; i < count; ++i) {
        sum += EmissiveEdge(polygon[i], polygon[(i + 1u) % count]);
    }
    return saturate(abs(dot(sum, normal)) * (0.5 / 3.14159265));
}

// Use the ray segment rather than an infinite ray, so the source surface cannot occlude itself.
bool EmissiveHitsTriangle(float3 origin, float3 direction, float distance, float3 a, float3 b, float3 c) {
    const float3 ab = b - a;
    const float3 ac = c - a;
    const float3 p = cross(direction, ac);
    const float det = dot(ab, p);
    if (abs(det) < 1e-7) {
        return false;
    }
    const float3 s = origin - a;
    const float3 q = cross(s, ab);
    const float invDet = 1.0 / det;
    const float u = dot(s, p) * invDet;
    const float v = dot(direction, q) * invDet;
    const float hit = dot(ac, q) * invDet;
    return u >= 0.0 && v >= 0.0 && u + v <= 1.0 && hit > 0.001 && hit < distance - 0.003;
}

float EmissiveVisibility(float3 origin, float3 point,
    constant float4* bounds, constant float4* geometry, uint count) {
    const float3 delta = point - origin;
    const float distance = length(delta);
    const float3 direction = delta / max(distance, 1e-6);
    const float3 invDirection = 1.0 / copysign(max(abs(direction), float3(1e-6)), direction);
    for (uint i = 0u; i < count;) {
        const float4 lo = bounds[i * 2u];
        const float4 hi = bounds[i * 2u + 1u];
        const float3 first = (lo.xyz - origin) * invDirection;
        const float3 last = (hi.xyz - origin) * invDirection;
        const float3 near = min(first, last);
        const float3 far = max(first, last);
        const float start = max(0.001, max(near.x, max(near.y, near.z)));
        const float end = min(distance - 0.003, min(far.x, min(far.y, far.z)));
        // Internal nodes jump over both child subtrees when the segment misses their box.
        bool branch = lo.w < 0.0;
        if (end < start) {
            i = branch ? uint(-lo.w - 1.0) : i + 1u;
            continue;
        }
        ++i;
        if (branch) {
            continue;
        }
        const uint begin = uint(lo.w) * 3u;
        const uint finish = begin + uint(hi.w) * 3u;
        for (uint triangle = begin; triangle < finish; triangle += 3u) {
            if (EmissiveHitsTriangle(origin, direction, distance, geometry[triangle].xyz,
                geometry[triangle + 1u].xyz, geometry[triangle + 2u].xyz)) {
                return 0.0;
            }
        }
    }
    return 1.0;
}

float3 EmissiveIrradiance(float3 world, float3 normal, float radius, constant float4* records) {
    const float4 counts = records[0];
    const uint emitters = uint(counts.z);
    const uint blockers = uint(counts.y);
    // Reflection-only radiance follows the diffuse prefix before the shared blockers.
    constant float4* bounds = records + 1u + uint(counts.x) * 4u;
    constant float4* geometry = bounds + blockers * 2u;
    float3 irradiance(0.0);
    // A world-space normal offset keeps both receivers and planar emitters clear of self hits.
    const float3 origin = world + normal * 0.006;
    for (uint i = 0; i < emitters; ++i) {
        const uint base = 1u + i * 4u;
        const float4 a = records[base];
        const float3 b = records[base + 1u].xyz;
        const float3 c = records[base + 2u].xyz;
        const float3 center = (a.xyz + b + c) / 3.0;
        const float3 ray = center - origin;
        if (dot(ray, ray) >= radius * radius ||
            (a.w == 0.0 && dot(cross(b - a.xyz, c - a.xyz), ray) >= 0.0)) {
            continue;
        }
        const float factor = EmissiveFormFactor(a.xyz - origin, b - origin, c - origin, normal);
        if (factor < 1e-5) {
            continue;
        }
        // Deterministic visibility samples reduce flicker as an emitter crosses the viewport edge.
        const float visible = (
            EmissiveVisibility(origin, mix(center, a.xyz, 0.5), bounds, geometry, blockers) +
            EmissiveVisibility(origin, mix(center, b, 0.5), bounds, geometry, blockers) +
            EmissiveVisibility(origin, mix(center, c, 0.5), bounds, geometry, blockers)) / 3.0;
        const float fade = 1.0 - smoothstep(radius * 0.65, radius, length(ray));
        irradiance += records[base + 3u].rgb * (factor * visible * fade);
    }
    return irradiance;
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
