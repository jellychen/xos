/**
 * @file world-reflection-shading.h
 * @brief Shared bounded emissive triangle tracing for Metal, GLES and Vulkan reflections.
 */

#ifndef NXR_ADAPTER_WORLD_REFLECTION_SHADING_H
#define NXR_ADAPTER_WORLD_REFLECTION_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Trace mirror rays and integrate finite world emitters over a rough specular lobe.
 */
inline constexpr auto worldReflectionShading = R"shader(
#ifdef __METAL_VERSION__
#define NXR_WORLD_RECORDS const device float4* records,
#define NXR_WORLD_FORWARD records,
#define NXR_WORLD_READ(index) records[index]
#define NXR_WORLD_ATAN2(y, x) atan2(y, x)
#else
#define NXR_WORLD_RECORDS
#define NXR_WORLD_FORWARD
#define NXR_WORLD_READ(index) NxrReadReflectionEmitter(index)
#define NXR_WORLD_ATAN2(y, x) atan(y, x)
#endif

struct NxrWorldRadiance {
    float3 radiance;
    float coverage;
    float distance;
};

float3 NxrWorldUnit(float3 value) {
    return value / sqrt(max(dot(value, value), 1e-20));
}

bool NxrWorldBoxHit(float3 origin, float3 inverseRay, float3 low, float3 high, float maximum) {
    // Include the error from clamping nearly parallel directions in the coarse slab test.
    float padding = maximum * 1e-6 + 1e-4;
    float3 a = (low - padding - origin) * inverseRay;
    float3 b = (high + padding - origin) * inverseRay;
    float3 near = min(a, b);
    float3 far = max(a, b);
    return max(0.001, max(near.x, max(near.y, near.z))) <=
           min(maximum, min(far.x, min(far.y, far.z)));
}

float NxrWorldTriangleHit(float3 origin, float3 direction, float maximum,
                         float3 a, float3 b, float3 c, bool doubleSided) {
    float3 ab = b - a;
    float3 ac = c - a;
    float3 p = cross(direction, ac);
    float determinant = dot(ab, p);
    if ((doubleSided ? abs(determinant) : determinant) <= 1e-7) {
        return 0.0;
    }
    float3 s = origin - a;
    float3 q = cross(s, ab);
    float invDet = 1.0 / determinant;
    float u = dot(s, p) * invDet;
    float v = dot(direction, q) * invDet;
    float t = dot(ac, q) * invDet;
    return u >= 0.0 && v >= 0.0 && u + v <= 1.0 && t > 0.001 && t < maximum ? t : 0.0;
}

bool NxrWorldBlocked(NXR_WORLD_RECORDS
                     float3 origin, float3 ray, float3 inverseRay, float maximum,
                     uint bounds, uint count) {
    uint geometry = bounds + count * 2u;
    for (uint node = 0u; node < count;) {
        float4 low = NXR_WORLD_READ(bounds + node * 2u);
        float4 high = NXR_WORLD_READ(bounds + node * 2u + 1u);
        bool branch = low.w < 0.0;
        if (!NxrWorldBoxHit(origin, inverseRay, low.xyz, high.xyz, maximum)) {
            node = branch ? uint(-low.w - 1.0) : node + 1u;
            continue;
        }
        ++node;
        if (branch) {
            continue;
        }
        uint first = geometry + uint(low.w) * 3u;
        uint end = first + uint(high.w) * 3u;
        for (uint index = first; index < end; index += 3u) {
            if (NxrWorldTriangleHit(origin, ray, maximum, NXR_WORLD_READ(index).xyz,
                                    NXR_WORLD_READ(index + 1u).xyz,
                                    NXR_WORLD_READ(index + 2u).xyz, true) > 0.0) {
                return true;
            }
        }
    }
    return false;
}

float4 NxrTraceWorldEmitter(NXR_WORLD_RECORDS float3 origin, float3 ray, float maximum,
                           float3 lower, float3 upper) {
    float3 sign = step(float3(0.0), ray) * 2.0 - 1.0;
    float3 inverseRay = sign / max(abs(ray), float3(1e-6));
    if (!NxrWorldBoxHit(origin, inverseRay, lower, upper, maximum)) {
        return float4(0.0);
    }

    uint emitters = uint(NXR_WORLD_READ(0u).x);
    uint blockers = uint(NXR_WORLD_READ(0u).y);
    float nearest = maximum;
    uint hitRecord = 0u;
    for (uint index = 0u; index < emitters; ++index) {
        uint first = 1u + 4u * index;
        float4 a = NXR_WORLD_READ(first);
        float t = NxrWorldTriangleHit(origin, ray, nearest, a.xyz,
            NXR_WORLD_READ(first + 1u).xyz, NXR_WORLD_READ(first + 2u).xyz, a.w > 0.0);
        if (t > 0.0) {
            nearest = t;
            hitRecord = first + 3u;
        }
    }

    // Exclude the hit surface from the visibility segment so it does not shadow itself.
    if (hitRecord == 0u || NxrWorldBlocked(NXR_WORLD_FORWARD origin, ray, inverseRay,
                                         nearest - 0.003, 1u + emitters * 4u, blockers)) {
        return float4(0.0);
    }
    return float4(NXR_WORLD_READ(hitRecord).rgb, nearest);
}

// Reject emitters that cannot overlap even the widest nonzero lobe around the reflected ray.
bool NxrRoughWorldBoxHit(float3 origin, float3 ray, float3 lower, float3 upper,
                         float cutoff, float maximum) {
    float3 toCenter = (lower + upper) * 0.5 - origin;
    float distance = length(toCenter);
    float radius = length(upper - lower) * 0.5;
    if (distance - radius >= maximum) {
        return false;
    }
    if (distance <= radius) {
        return true;
    }
    float sine = radius / distance;
    float cosine = sqrt(max(0.0, 1.0 - sine * sine));
    float combined = cutoff * cosine - sqrt(max(0.0, 1.0 - cutoff * cutoff)) * sine;
    return dot(ray, toCenter) >= (combined - 1e-5) * distance;
}

// Integrate a normalized GGX-shaped lobe over the emitter's actual angular footprint.
// The three deterministic quadrature points blend continuously through its soft edge.
float NxrRoughWorldDensity(float3 direction, float3 ray, float3 normal,
                           float alphaSquared, float cutoff) {
    if (dot(direction, normal) <= 0.0) {
        return 0.0;
    }
    float cosine = clamp(dot(direction, ray), 0.0, 1.0);
    float denominator = (1.0 - cosine * cosine) + alphaSquared * cosine * cosine;
    return smoothstep(cutoff, min(1.0, cutoff + 0.10), cosine) *
           alphaSquared * cosine / (3.14159265 * denominator * denominator);
}

NxrWorldRadiance NxrRoughWorldReflection(NXR_WORLD_RECORDS
    float3 origin, float3 ray, float3 normal, float roughness, float maximum,
    float3 lower, float3 upper) {
    NxrWorldRadiance result;
    result.radiance = float3(0.0);
    result.coverage = 0.0;
    result.distance = 0.0;
    float alpha = roughness * roughness;
    float alphaSquared = alpha * alpha;
    float cutoff = clamp(1.0 - alpha * 1.4, 0.45, 0.985);
    if (!NxrRoughWorldBoxHit(origin, ray, lower, upper, cutoff, maximum)) {
        return result;
    }

    uint emitters = uint(NXR_WORLD_READ(0u).x);
    uint blockers = uint(NXR_WORLD_READ(0u).y);
    for (uint index = 0u; index < emitters; ++index) {
        uint first = 1u + 4u * index;
        float4 a = NXR_WORLD_READ(first);
        float3 b = NXR_WORLD_READ(first + 1u).xyz;
        float3 c = NXR_WORLD_READ(first + 2u).xyz;
        float3 v0 = a.xyz - origin;
        float3 v1 = b - origin;
        float3 v2 = c - origin;
        float3 faceNormal = cross(b - a.xyz, c - a.xyz);
        if (a.w <= 0.0 && dot(faceNormal, v0) >= 0.0) {
            continue;
        }

        float3 u0 = NxrWorldUnit(v0);
        float3 u1 = NxrWorldUnit(v1);
        float3 u2 = NxrWorldUnit(v2);
        float angle = 2.0 * NXR_WORLD_ATAN2(abs(dot(u0, cross(u1, u2))),
            1.0 + dot(u0, u1) + dot(u1, u2) + dot(u2, u0));
        float3 center = (v0 + v1 + v2) / 3.0;
        float3 p0 = mix(center, v0, 0.5);
        float3 p1 = mix(center, v1, 0.5);
        float3 p2 = mix(center, v2, 0.5);
        float w0 = NxrRoughWorldDensity(NxrWorldUnit(p0), ray, normal, alphaSquared, cutoff);
        float w1 = NxrRoughWorldDensity(NxrWorldUnit(p1), ray, normal, alphaSquared, cutoff);
        float w2 = NxrRoughWorldDensity(NxrWorldUnit(p2), ray, normal, alphaSquared, cutoff);
        float sum = w0 + w1 + w2;
        float coverage = angle * (sum / 3.0);
        if (!(coverage > 1e-5)) {
            continue;
        }

        // Trace the lobe-weighted point once per contributing triangle for bounded visibility.
        float3 segment = (p0 * w0 + p1 * w1 + p2 * w2) / sum;
        float distance = length(segment);
        if (distance <= 0.004 || distance >= maximum) {
            continue;
        }
        float3 direction = segment / distance;
        float3 sign = step(float3(0.0), direction) * 2.0 - 1.0;
        float3 inverse = sign / max(abs(direction), float3(1e-6));
        if (NxrWorldBlocked(NXR_WORLD_FORWARD origin, direction, inverse, distance - 0.003,
                            1u + emitters * 4u, blockers)) {
            continue;
        }

        coverage *= 1.0 - smoothstep(0.8, 1.0, distance / maximum);
        result.radiance += NXR_WORLD_READ(first + 3u).rgb * coverage;
        result.coverage += coverage;
        result.distance += distance * coverage;
    }

    // Approximate quadrature near a large source can overshoot unit energy.
    result.distance /= max(result.coverage, 1e-6);
    result.radiance /= max(result.coverage, 1.0);
    result.coverage = min(1.0, result.coverage);
    return result;
}

NxrWorldRadiance NxrSampleWorldReflection(NXR_WORLD_RECORDS
    float3 origin, float3 ray, float3 normal, float roughness, float maximum,
    float4 lower, float4 upper, float worldWeight) {
    NxrWorldRadiance result;
    result.radiance = float3(0.0);
    result.coverage = 0.0;
    result.distance = 0.0;
    if (lower.w <= 0.0 || worldWeight <= 0.001 || dot(ray, normal) <= 0.0) {
        return result;
    }

    // Keep exact visibility and edge positions for mirrors. Blend into area integration
    // only as the material moves away from a mirror-like reflectance distribution.
    float lobe = smoothstep(0.10, 0.32, roughness);
    if (lobe < 1.0) {
        float4 hit = NxrTraceWorldEmitter(NXR_WORLD_FORWARD origin, ray, maximum,
                                         lower.xyz, upper.xyz);
        if (hit.w > 0.0) {
            result.coverage = (1.0 - lobe) * (1.0 - smoothstep(0.8, 1.0, hit.w / maximum));
            result.radiance = hit.rgb * result.coverage;
            result.distance = hit.w * result.coverage;
        }
    }
    if (lobe > 0.0) {
        NxrWorldRadiance rough = NxrRoughWorldReflection(NXR_WORLD_FORWARD
            origin, ray, normal, roughness, maximum, lower.xyz, upper.xyz);
        result.radiance += rough.radiance * lobe;
        result.coverage += rough.coverage * lobe;
        result.distance += rough.distance * rough.coverage * lobe;
    }
    result.distance /= max(result.coverage, 1e-6);
    return result;
}

#undef NXR_WORLD_RECORDS
#undef NXR_WORLD_FORWARD
#undef NXR_WORLD_READ
#undef NXR_WORLD_ATAN2
)shader";

}  // namespace XOS::Nerion::Detail
#endif
