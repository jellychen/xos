/**
 * @file world-reflection-shading.h
 * @brief Metal world reflection shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_POSTPROCESS_WORLD_REFLECTION_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_POSTPROCESS_WORLD_REFLECTION_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Trace mirror rays and integrate finite world emitters over a rough specular lobe.
 */
inline constexpr auto kMetalWorldReflectionShading = R"metal(
#define NXR_RENDER_WORLD_RECORDS const device float4* records,
#define NXR_RENDER_WORLD_FORWARD records,
#define NXR_RENDER_WORLD_READ(index) records[index]
#define NXR_RENDER_WORLD_ATAN2(y, x) atan2(y, x)

#ifndef NXR_RENDER_REFLECTION_LOOP
#define NXR_RENDER_REFLECTION_LOOP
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

/*
 * Preserve the signed determinant to select front or back radiance without
 * evaluating a second intersection. Visibility-only callers use X alone.
 */
float2 NxrWorldTriangleHit(float3 origin, float3 direction, float maximum,
                         float3 a, float3 b, float3 c, bool doubleSided) {
    float3 ab = b - a;
    float3 ac = c - a;
    float3 p = cross(direction, ac);
    float determinant = dot(ab, p);
    if ((doubleSided ? abs(determinant) : determinant) <= 1e-7) {
        return float2(0.0, 0.0);
    }
    float3 s = origin - a;
    float3 q = cross(s, ab);
    float invDet = 1.0 / determinant;
    float u = dot(s, p) * invDet;
    float v = dot(direction, q) * invDet;
    float t = dot(ac, q) * invDet;
    bool hit = u >= 0.0 && v >= 0.0 && u + v <= 1.0 && t > 0.001 && t < maximum;
    return float2(hit ? t : 0.0, determinant);
}

/*
 * Only reflection proxies use the spare lanes. Authored double-sided
 * emitters share the same radiance on both sides.
 */
float3 NxrWorldFaceColor(NXR_RENDER_WORLD_RECORDS uint first, bool reverseFace) {
    float4 color = NXR_RENDER_WORLD_READ(first + 3u);
    return reverseFace ? float3(NXR_RENDER_WORLD_READ(first + 1u).w,
        NXR_RENDER_WORLD_READ(first + 2u).w, color.w) : color.rgb;
}

bool NxrWorldBlocked(NXR_RENDER_WORLD_RECORDS
                     float3 origin, float3 ray, float3 inverseRay, float maximum,
                     uint bounds, uint count) {
    uint geometry = bounds + count * 2u;
    NXR_RENDER_REFLECTION_LOOP
    for (uint node = 0u; node < count;) {
        float4 low = NXR_RENDER_WORLD_READ(bounds + node * 2u);
        float4 high = NXR_RENDER_WORLD_READ(bounds + node * 2u + 1u);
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
        NXR_RENDER_REFLECTION_LOOP
        for (uint index = first; index < end; index += 3u) {
            if (NxrWorldTriangleHit(origin, ray, maximum, NXR_RENDER_WORLD_READ(index).xyz,
                                    NXR_RENDER_WORLD_READ(index + 1u).xyz,
                                    NXR_RENDER_WORLD_READ(index + 2u).xyz, true).x > 0.0) {
                return true;
            }
        }
    }
    return false;
}

float4 NxrTraceWorldEmitter(NXR_RENDER_WORLD_RECORDS float3 origin, float3 ray, float maximum,
                           float3 lower, float3 upper) {
    float3 sign = step(float3(0.0, 0.0, 0.0), ray) * 2.0 - 1.0;
    float3 inverseRay = sign / max(abs(ray), float3(1e-6, 1e-6, 1e-6));
    if (!NxrWorldBoxHit(origin, inverseRay, lower, upper, maximum)) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    float4 counts = NXR_RENDER_WORLD_READ(0u);
    uint emitters = uint(counts.x);
    uint blockers = uint(counts.y);
    float nearest = maximum;
    uint hitRecord = 0u;
    bool reverseFace = false;
    NXR_RENDER_REFLECTION_LOOP
    for (uint index = uint(counts.w); index < emitters; ++index) {
        uint first = 1u + 4u * index;
        float4 a = NXR_RENDER_WORLD_READ(first);
        float2 hit = NxrWorldTriangleHit(origin, ray, nearest, a.xyz,
            NXR_RENDER_WORLD_READ(first + 1u).xyz, NXR_RENDER_WORLD_READ(first + 2u).xyz, a.w != 0.0);
        if (hit.x > 0.0) {
            nearest = hit.x;
            hitRecord = first;
            reverseFace = a.w < 0.0 && hit.y < 0.0;
        }
    }

    // Exclude the hit surface from the visibility segment so it does not shadow itself.
    if (hitRecord == 0u || NxrWorldBlocked(NXR_RENDER_WORLD_FORWARD origin, ray, inverseRay,
                                         nearest - 0.003, 1u + emitters * 4u, blockers)) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    return float4(NxrWorldFaceColor(NXR_RENDER_WORLD_FORWARD hitRecord, reverseFace), nearest);
}

/**
 * @brief Recover the missing fraction of one sampled direction from the nearest lit surface.
 * @param origin Biased world position of the receiver.
 * @param ray Same visible-GGX direction used for the screen trace.
 * @param maximum World-space trace range.
 * @param lower Minimum bounds of the reflection records.
 * @param upper Maximum bounds of the reflection records.
 * @param missing Remaining confidence after the screen trace.
 * @return Premultiplied radiance, distance and coverage for the offscreen contribution.
 */
NxrWorldRadiance NxrFillReflectionRay(NXR_RENDER_WORLD_RECORDS float3 origin, float3 ray,
    float maximum, float3 lower, float3 upper, float missing) {
    NxrWorldRadiance result;
    result.radiance = float3(0.0, 0.0, 0.0);
    result.distance = 0.0;
    result.coverage = 0.0;
    if (missing > 0.001) {
        float4 hit = NxrTraceWorldEmitter(NXR_RENDER_WORLD_FORWARD origin, ray, maximum, lower, upper);
        if (hit.w > 0.0) {
            result.coverage = missing * (1.0 - smoothstep(0.8, 1.0, hit.w / maximum));
            result.radiance = hit.rgb * result.coverage;
            result.distance = hit.w * result.coverage;
        }
    }
    return result;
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

/**
 * @brief Test visibility and distance falloff at one point of an emitter triangle.
 * @param origin Reflection receiver offset by its geometric bias.
 * @param segment Vector from the receiver to the quadrature point on the emitter.
 * @param ray Unit direction along the center of the specular lobe.
 * @param normal Receiver normal used to reject directions below the surface.
 * @param alphaSquared Squared GGX slope parameter.
 * @param cutoff Cosine of the widest direction with nonzero lobe weight.
 * @param maximum Maximum traced distance in world units.
 * @param blockerBounds First hierarchy record after the emitter records.
 * @param blockers Number of hierarchy records stored as pairs of bounds.
 * @return Visible lobe weight and its weighted ray length.
 */
float2 NxrRoughWorldVisibleTap(NXR_RENDER_WORLD_RECORDS float3 origin, float3 segment,
                              float3 ray, float3 normal, float alphaSquared, float cutoff,
                              float maximum, uint blockerBounds, uint blockers) {
    float distance = length(segment);
    if (distance <= 0.004 || distance >= maximum) {
        return float2(0.0, 0.0);
    }
    float3 direction = segment / distance;
    float weight = NxrRoughWorldDensity(direction, ray, normal, alphaSquared, cutoff);
    if (weight <= 0.0) {
        return float2(0.0, 0.0);
    }
    if (blockers > 0u) {
        float3 sign = step(float3(0.0, 0.0, 0.0), direction) * 2.0 - 1.0;
        float3 inverse = sign / max(abs(direction), float3(1e-6, 1e-6, 1e-6));
        // Stop in front of the sampled triangle so it cannot occlude its own radiance.
        if (NxrWorldBlocked(NXR_RENDER_WORLD_FORWARD origin, direction, inverse, distance - 0.003,
                            blockerBounds, blockers)) {
            return float2(0.0, 0.0);
        }
    }
    float visible = weight * (1.0 - smoothstep(0.8, 1.0, distance / maximum));
    return float2(visible, distance * visible);
}

NxrWorldRadiance NxrRoughWorldReflection(NXR_RENDER_WORLD_RECORDS
    float3 origin, float3 ray, float3 normal, float roughness, float maximum,
    float3 lower, float3 upper) {
    NxrWorldRadiance result;
    result.radiance = float3(0.0, 0.0, 0.0);
    result.coverage = 0.0;
    result.distance = 0.0;
    float alpha = roughness * roughness;
    float alphaSquared = alpha * alpha;
    float cutoff = clamp(1.0 - alpha * 1.4, 0.45, 0.985);
    if (!NxrRoughWorldBoxHit(origin, ray, lower, upper, cutoff, maximum)) {
        return result;
    }

    float4 counts = NXR_RENDER_WORLD_READ(0u);
    uint emitters = uint(counts.x);
    uint blockers = uint(counts.y);
    uint blockerBounds = 1u + emitters * 4u;
    NXR_RENDER_REFLECTION_LOOP
    for (uint index = uint(counts.w); index < emitters; ++index) {
        uint first = 1u + 4u * index;
        float4 a = NXR_RENDER_WORLD_READ(first);
        float3 b = NXR_RENDER_WORLD_READ(first + 1u).xyz;
        float3 c = NXR_RENDER_WORLD_READ(first + 2u).xyz;
        // A triangle outside the lobe cannot contribute any strata. Reject it before
        // building sample directions or querying the visibility hierarchy.
        if (!NxrRoughWorldBoxHit(origin, ray, min(a.xyz, min(b, c)),
                                max(a.xyz, max(b, c)), cutoff, maximum)) {
            continue;
        }
        float3 v0 = a.xyz - origin;
        float3 v1 = b - origin;
        float3 v2 = c - origin;
        float3 faceNormal = cross(b - a.xyz, c - a.xyz);
        bool reverseFace = dot(faceNormal, v0) >= 0.0;
        if (a.w == 0.0 && reverseFace) {
            continue;
        }

        float3 u0 = NxrWorldUnit(v0);
        float3 u1 = NxrWorldUnit(v1);
        float3 u2 = NxrWorldUnit(v2);
        float angle = 2.0 * NXR_RENDER_WORLD_ATAN2(abs(dot(u0, cross(u1, u2))),
            1.0 + dot(u0, u1) + dot(u1, u2) + dot(u2, u0));
        if (!(angle > 1e-7)) {
            continue;
        }

        // Integrate 16 equal-area strata. Adjacent centroids see different portions of
        // a moving blocker, so the reflected energy follows partial visibility.
        float3 du = (v1 - v0) * 0.25;
        float3 dv = (v2 - v0) * 0.25;
        float3 offset = (du + dv) / 3.0;
        float2 visible = float2(0.0, 0.0);
        for (int row = 0; row < 4; ++row) {
            for (int column = 0; column < 4 - row; ++column) {
                float3 cell = v0 + du * float(column) + dv * float(row);
                visible += NxrRoughWorldVisibleTap(NXR_RENDER_WORLD_FORWARD
                    origin, cell + offset, ray, normal, alphaSquared, cutoff,
                    maximum, blockerBounds, blockers);
                if (column + row < 3) {
                    // The inverted triangle exists only in a full cell inside the emitter.
                    visible += NxrRoughWorldVisibleTap(NXR_RENDER_WORLD_FORWARD
                        origin, cell + 2.0 * offset, ray, normal, alphaSquared, cutoff,
                        maximum, blockerBounds, blockers);
                }
            }
        }
        float pointArea = angle / 16.0;
        float coverage = visible.x * pointArea;
        result.radiance += NxrWorldFaceColor(NXR_RENDER_WORLD_FORWARD first,
            a.w < 0.0 && reverseFace) * coverage;
        result.coverage += coverage;
        result.distance += visible.y * pointArea;
    }

    // Approximate quadrature near a large source can overshoot unit energy.
    result.distance /= max(result.coverage, 1e-6);
    result.radiance /= max(result.coverage, 1.0);
    result.coverage = min(1.0, result.coverage);
    return result;
}

NxrWorldRadiance NxrSampleWorldReflection(NXR_RENDER_WORLD_RECORDS
    float3 origin, float3 ray, float3 normal, float roughness, float maximum,
    float4 lower, float4 upper, float worldWeight, bool prefiltered) {
    NxrWorldRadiance result;
    result.radiance = float3(0.0, 0.0, 0.0);
    result.coverage = 0.0;
    result.distance = 0.0;
    if (lower.w <= 0.0 || worldWeight <= 0.001 || dot(ray, normal) <= 0.0) {
        return result;
    }

    /*
     * The filtered surface path already integrated the GGX directions. Its
     * residual weight represents only the central mirror ray. Applying the
     * 16-tap area integral again would blur that ray and duplicate visibility work.
     */
    float lobe = prefiltered && upper.w > 0.0 ? 0.0 : smoothstep(0.10, 0.32, roughness);
    if (lobe < 1.0) {
        float4 hit = NxrTraceWorldEmitter(NXR_RENDER_WORLD_FORWARD origin, ray, maximum,
                                         lower.xyz, upper.xyz);
        if (hit.w > 0.0) {
            result.coverage = (1.0 - lobe) * (1.0 - smoothstep(0.8, 1.0, hit.w / maximum));
            result.radiance = hit.rgb * result.coverage;
            result.distance = hit.w * result.coverage;
        }
    }
    if (lobe > 0.0) {
        NxrWorldRadiance rough = NxrRoughWorldReflection(NXR_RENDER_WORLD_FORWARD
            origin, ray, normal, roughness, maximum, lower.xyz, upper.xyz);
        result.radiance += rough.radiance * lobe;
        result.coverage += rough.coverage * lobe;
        result.distance += rough.distance * rough.coverage * lobe;
    }
    result.distance /= max(result.coverage, 1e-6);
    return result;
}

#undef NXR_RENDER_WORLD_RECORDS
#undef NXR_RENDER_WORLD_FORWARD
#undef NXR_RENDER_WORLD_READ
#undef NXR_RENDER_WORLD_ATAN2
)metal";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_METAL_SHADER_POSTPROCESS_WORLD_REFLECTION_SHADING_H
