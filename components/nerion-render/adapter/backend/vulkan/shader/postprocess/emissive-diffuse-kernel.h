/**
 * @file emissive-diffuse-kernel.h
 * @brief Vulkan emissive diffuse kernel.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_EMISSIVE_DIFFUSE_KERNEL_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_EMISSIVE_DIFFUSE_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Integration over the bounded world-space emissive and visibility records.
 */
inline constexpr auto kVulkanEmissiveDiffuse = R"glsl(
#ifdef NXR_RENDER_GI_GATHER
#ifndef NXR_RENDER_EMISSIVE_ANGLE
#define NXR_RENDER_EMISSIVE_ANGLE(y, x) atan(y, x)
#endif
#ifndef NXR_RENDER_EMISSIVE_LOOP
#define NXR_RENDER_EMISSIVE_LOOP
#endif

vec3 EmissiveUnit(vec3 v) {
    float squared = dot(v, v);
    return squared > 1e-20 ? v * inversesqrt(squared) : vec3(0.0, 0.0, 0.0);
}

vec3 EmissiveEdge(vec3 a, vec3 b) {
    vec3 edge = cross(a, b);
    float sine = length(edge);
    return edge * (NXR_RENDER_EMISSIVE_ANGLE(sine, dot(a, b)) / max(sine, 1e-7));
}

float EmissiveFormFactor(vec3 a, vec3 b, vec3 c, vec3 normal) {
    // Clip inscribed directions before normalizing, so lights can cross the receiver's horizon.
    vec3 vertices[3];
    vertices[0] = a;
    vertices[1] = b;
    vertices[2] = c;
    vec3 polygon[4];
    uint count = 0u;
    vec3 previous = c;
    float previousHeight = dot(previous, normal);
    for (uint i = 0u; i < 3u; ++i) {
        vec3 current = vertices[i];
        float height = dot(current, normal);
        if ((height > 0.0) != (previousHeight > 0.0)) {
            polygon[count++] = EmissiveUnit(mix(previous, current, previousHeight / (previousHeight - height)));
        }
        if (height > 0.0) {
            polygon[count++] = EmissiveUnit(current);
        }
        previous = current;
        previousHeight = height;
    }
    if (count < 3u) {
        return 0.0;
    }
    vec3 sum = vec3(0.0, 0.0, 0.0);
    for (uint i = 0u; i < count; ++i) {
        sum += EmissiveEdge(polygon[i], polygon[(i + 1u) % count]);
    }
    return clamp(abs(dot(sum, normal)) * (0.5 / 3.14159265), 0.0, 1.0);
}

// Use the ray segment rather than an infinite ray, so the source surface cannot occlude itself.
bool EmissiveHitsTriangle(vec3 origin, vec3 direction, float distance, vec3 a, vec3 b, vec3 c) {
    vec3 ab = b - a;
    vec3 ac = c - a;
    vec3 p = cross(direction, ac);
    float det = dot(ab, p);
    if (abs(det) < 1e-7) {
        return false;
    }
    vec3 s = origin - a;
    vec3 q = cross(s, ab);
    float invDet = 1.0 / det;
    float u = dot(s, p) * invDet;
    float v = dot(direction, q) * invDet;
    float hit = dot(ac, q) * invDet;
    return u >= 0.0 && v >= 0.0 && u + v <= 1.0 && hit > 0.001 && hit < distance - 0.003;
}

float EmissiveVisibility(vec3 origin, vec3 endpoint,
    uint bounds, uint geometry, uint count) {
    vec3 delta = endpoint - origin;
    float distance = length(delta);
    vec3 direction = delta / max(distance, 1e-6);
    vec3 directionSign = 2.0 * step(0.0, direction) - 1.0;
    vec3 invDirection = 1.0 / (max(abs(direction), vec3(1e-6, 1e-6, 1e-6)) * directionSign);
    NXR_RENDER_EMISSIVE_LOOP
    for (uint i = 0u; i < count;) {
        vec4 lo = ReadEmitter(bounds + i * 2u);
        vec4 hi = ReadEmitter(bounds + i * 2u + 1u);
        vec3 first = (lo.xyz - origin) * invDirection;
        vec3 last = (hi.xyz - origin) * invDirection;
        vec3 near = min(first, last);
        vec3 far = max(first, last);
        float start = max(0.001, max(near.x, max(near.y, near.z)));
        float end = min(distance - 0.003, min(far.x, min(far.y, far.z)));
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
        uint begin = uint(lo.w) * 3u;
        uint finish = begin + uint(hi.w) * 3u;
        NXR_RENDER_EMISSIVE_LOOP
        for (uint record = begin; record < finish; record += 3u) {
            if (EmissiveHitsTriangle(origin, direction, distance, ReadEmitter(geometry + record).xyz,
                ReadEmitter(geometry + record + 1u).xyz, ReadEmitter(geometry + record + 2u).xyz)) {
                return 0.0;
            }
        }
    }
    return 1.0;
}

vec3 EmissiveIrradiance(vec3 world, vec3 normal, float radius) {
    vec4 counts = ReadEmitter(0u);
    uint emitters = uint(counts.z);
    uint blockers = uint(counts.y);
    // Reflection-only radiance follows the diffuse prefix before the shared blockers.
    uint bounds = 1u + uint(counts.x) * 4u;
    uint geometry = bounds + blockers * 2u;
    vec3 irradiance = vec3(0.0, 0.0, 0.0);
    // A world-space normal offset keeps both receivers and planar emitters clear of self hits.
    vec3 origin = world + normal * 0.006;
    NXR_RENDER_EMISSIVE_LOOP
    for (uint i = 0u; i < emitters; ++i) {
        uint base = 1u + i * 4u;
        vec4 a = ReadEmitter(base);
        vec3 b = ReadEmitter(base + 1u).xyz;
        vec3 c = ReadEmitter(base + 2u).xyz;
        vec3 center = (a.xyz + b + c) / 3.0;
        vec3 ray = center - origin;
        if (dot(ray, ray) >= radius * radius ||
            (a.w == 0.0 && dot(cross(b - a.xyz, c - a.xyz), ray) >= 0.0)) {
            continue;
        }
        float factor = EmissiveFormFactor(a.xyz - origin, b - origin, c - origin, normal);
        if (factor < 1e-5) {
            continue;
        }
        // Deterministic visibility samples reduce flicker as an emitter crosses the viewport edge.
        float visible = (
            EmissiveVisibility(origin, mix(center, a.xyz, 0.5), bounds, geometry, blockers) +
            EmissiveVisibility(origin, mix(center, b, 0.5), bounds, geometry, blockers) +
            EmissiveVisibility(origin, mix(center, c, 0.5), bounds, geometry, blockers)) / 3.0;
        float fade = 1.0 - smoothstep(radius * 0.65, radius, length(ray));
        irradiance += ReadEmitter(base + 3u).rgb * (factor * visible * fade);
    }
    return irradiance;
}
#endif
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_EMISSIVE_DIFFUSE_KERNEL_H
