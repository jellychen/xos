/**
 * @file glsl-screen-reflections.h
 * @brief Shared GLES and Vulkan opaque reflection trace and IBL replacement.
 */

#ifndef NXR_ADAPTER_GLSL_SCREEN_REFLECTIONS_H
#define NXR_ADAPTER_GLSL_SCREEN_REFLECTIONS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Follow a reflected ray through the opaque depth buffer and replace valid IBL hits.
 */
inline constexpr auto glslScreenReflectionTools = R"glsl(
ivec2 NativePixel(ivec2 pixel, ivec2 size) {
#ifdef NXR_GLES
    return ivec2(pixel.x, size.y - 1 - pixel.y);
#else
    return pixel;
#endif
}

float RayDepth(vec2 uv, ivec2 size) {
    ivec2 pixel = clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);
    return texelFetch(depthImage, NativePixel(pixel, size), 0).r;
}

vec3 NxrReflectionUnit(vec3 value) {
    float squared = dot(value, value);
    return squared > 1e-20 ? value * inversesqrt(squared) : vec3(0.0);
}

float EyeDepth(float deviceDepth, bool orthographic) {
    return orthographic ? mix(trace.x, trace.y, deviceDepth)
        : trace.x * trace.y / mix(trace.y, trace.x, deviceDepth);
}

float TraceLength(vec4 start, vec4 delta, bool orthographic) {
    float depth = orthographic ? start.z : start.w;
    float direction = orthographic ? delta.z : delta.w;
    float low = orthographic ? 0.0 : trace.x;
    float high = orthographic ? 1.0 : trace.y;
    if (depth < low || depth > high) {
        return 0.0;
    }
    if (direction < 0.0) {
        return min(trace.z, (depth - low) / -direction);
    }
    return direction > 0.0 ? min(trace.z, (high - depth) / direction) : trace.z;
}

vec3 Project(vec4 clip) {
    return clip.xyz / clip.w * vec3(0.5, -0.5, 1.0) + vec3(0.5, 0.5, 0.0);
}
)glsl";

/**
 * @brief Trace and optionally store signed specular correction beside receiver guides.
 */
inline constexpr auto glslScreenReflections = R"glsl(
#ifndef NXR_SSR_COMPOSITE
vec4 ReflectionMiss(bool atlas) {
    if (!atlas) {
        discard;
    }
    return vec4(0.0);
}

// Return radiance and world distance for the first accepted screen crossing, with its confidence.
vec4 TraceScreenReflection(vec3 rayOrigin, vec3 ray, float bias, float roughness,
                           float roughnessFade, ivec2 size, bool orthographic,
                           int maxSteps, out float confidence) {
    confidence = 0.0;
    vec4 start = worldToClip * vec4(rayOrigin, 1.0);
    vec4 delta = worldToClip * vec4(ray, 0.0);
    float distance = TraceLength(start, delta, orthographic);
    if (distance <= bias) {
        return vec4(0.0);
    }

    // Clip the projected segment to the View before reading its depth pixels.
    vec3 first = Project(start);
    vec4 finish = start + delta * distance;
    vec3 projected = Project(finish) - first;
    vec2 boundary = mix(vec2(0.0), vec2(1.0), greaterThan(projected.xy, vec2(0.0)));
    vec2 limits = mix(vec2(1.0), (boundary - first.xy) / projected.xy,
        greaterThan(abs(projected.xy), vec2(1e-6)));
    float end = clamp(min(limits.x, limits.y), 0.0, 1.0);
    float span = max(abs(projected.x) * float(size.x), abs(projected.y) * float(size.y));
    if (span * end <= 3.0) {
        return vec4(0.0);
    }

    // Skip the source footprint and refine the first plausible front-to-back depth crossing.
    int count = clamp(int(ceil(span * end * 0.5)), 1, maxSteps);
    float skip = 2.0 / span;
    float stride = (end - skip) / float(count);
    float previous = skip;
    vec3 initial = first + projected * skip;
    bool inFront = initial.z < RayDepth(initial.xy, size);
    for (int stepIndex = 1; stepIndex <= count; ++stepIndex) {
        float t = skip + float(stepIndex) * stride;
        vec3 point = first + projected * t;
        float hitDepth = RayDepth(point.xy, size);
        if (hitDepth < 1.0 && point.z >= hitDepth && inFront) {
            float low = previous;
            float high = t;
            for (int refinement = 0; refinement < 5; ++refinement) {
                float midpoint = (low + high) * 0.5;
                vec3 candidate = first + projected * midpoint;
                if (candidate.z < RayDepth(candidate.xy, size)) {
                    low = midpoint;
                } else {
                    high = midpoint;
                }
            }

            vec3 hit = first + projected * high;
            float depthAtHit = RayDepth(hit.xy, size);
            float thickness = EyeDepth(hit.z, orthographic) - EyeDepth(depthAtHit, orthographic);
            if (depthAtHit < 1.0 && thickness >= 0.0 && thickness < trace.w) {
                vec2 border = min(hit.xy, 1.0 - hit.xy);
                float edge = smoothstep(0.0, 0.065, min(border.x, border.y));
                float travel = high * start.w / mix(finish.w, start.w, high);
                float range = 1.0 - smoothstep(0.7, 1.0, travel);
                float footprint = span * high * roughness * roughness * 0.35;
                float lod = log2(max(1.0, footprint));
#ifdef NXR_GLES
                vec2 sampleUv = vec2(hit.x, 1.0 - hit.y);
#else
                vec2 sampleUv = hit.xy;
#endif
                vec4 incoming = textureLod(sceneImage, sampleUv, lod);
                float nearConfidence = smoothstep(2.0, 6.0, span * high);
                confidence = roughnessFade * edge * range * nearConfidence * incoming.a *
                    (1.0 - smoothstep(trace.w * 0.4, trace.w, thickness));
                return vec4(incoming.rgb / max(incoming.a, 1e-4), distance * travel);
            }
        }
        inFront = point.z < hitDepth;
        previous = t;
    }
    return vec4(0.0);
}

// Average confidence over the lobe, including misses. Normalize only the conditional
// radiance and hit distance, so a partially visible reflector leaves room for world lighting.
vec4 TraceScreenReflectionLobe(vec3 origin, vec3 incident, vec3 normal, vec3 mirror,
    float bias, float roughness, float roughnessFade, ivec2 size, ivec2 cell, bool orthographic,
    out float confidence) {
    int maxSteps = int(weights.y);
    float sideShare = NxrRoughReflectionShare(roughness, dot(-incident, normal), eye.w > 0.0);
    confidence = 0.0;
    vec4 total = vec4(0.0);
    // Once the GGX lobe represents the full reflection, the long mirror trace adds no coverage.
    if (sideShare < 1.0) {
        vec4 center = TraceScreenReflection(origin, mirror, bias, roughness, roughnessFade,
            size, orthographic, maxSteps, confidence);
        if (sideShare <= 0.0) {
            return center;
        }
        confidence *= 1.0 - sideShare;
        total = center * confidence;
    }

    NxrRoughReflectionLobe lobe = NxrPrepareRoughReflection(-incident, normal, roughness);
    vec2 shift = NxrRoughReflectionShift(uint(cell.x), uint(cell.y), uint(eye.w) - 1u);
    // Peripheral samples cover a wider footprint and can use fewer depth reads.
    int sideSteps = max(8, maxSteps / 4);
    for (int index = 0; index < NXR_ROUGH_REFLECTION_SAMPLES; ++index) {
        vec3 ray = NxrRoughReflectionRay(lobe, incident, shift, index);
        if (dot(ray, normal) > 0.0) {
            float hitWeight;
            vec4 hit = TraceScreenReflection(origin, ray, bias, roughness * 0.85,
                roughnessFade, size, orthographic, sideSteps, hitWeight);
            hitWeight *= sideShare / float(NXR_ROUGH_REFLECTION_SAMPLES);
            confidence += hitWeight;
            total += hit * hitWeight;
        }
    }
    return confidence > 1e-6 ? total / confidence : vec4(0.0);
}

void main() {
    ivec2 size = textureSize(normalImage, 0);
    bool atlas = weights.w > 0.0;
    int sampleStride = max(1, int(weights.w));
    ivec2 grid = NxrReflectionGrid(size, sampleStride);
    ivec2 cell = NativePixel(ivec2(gl_FragCoord.xy), grid);
    bool guide = atlas && cell.x >= grid.x;
    ivec2 pixel = NxrReflectionGuidePixel(cell - ivec2(guide ? grid.x : 0, 0), size, sampleStride);
    ivec2 native = NativePixel(pixel, size);
    vec4 surface = texelFetch(normalImage, native, 0);
    if (guide) {
        float depth = texelFetch(depthImage, native, 0).r;
        vec3 position = NxrReflectionPosition(pixel, size, depth, clipToWorld);
        outputColor = NxrReflectionReceiver(position, NxrReflectionUnit(surface.xyz), eye.xyz, depth);
        return;
    }
    float roughness = abs(surface.w);
    float roughnessFade = 1.0 - smoothstep(0.28, 0.72, roughness);
    if (roughnessFade <= 0.0) {
        outputColor = ReflectionMiss(atlas);
        return;
    }
    vec3 response = NxrScreenSpecular(texelFetch(responseImage, native, 0));
    if (max(response.x, max(response.y, response.z)) < 0.002) {
        outputColor = ReflectionMiss(atlas);
        return;
    }

    // Recover the shaded world position and the material's perturbed normal.
    float depth = texelFetch(depthImage, native, 0).r;
    vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
    vec2 ndc = uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
    vec4 world = clipToWorld * vec4(ndc, depth, 1.0);
    vec3 origin = world.xyz / world.w;
    vec3 normal = NxrReflectionUnit(surface.xyz);
    bool orthographic = weights.z > 0.0;
    vec3 incident = orthographic ? -camera.xyz : NxrReflectionUnit(origin - camera.xyz);
    vec3 ray = reflect(incident, normal);
    float bias = min(trace.w * 0.1, 0.02);
    vec3 rayOrigin = origin + normal * bias;
    float screenWeight;
    vec4 screenHit = TraceScreenReflectionLobe(rayOrigin, incident, normal, ray, bias,
        roughness, roughnessFade, size, cell, orthographic, screenWeight);
    // Retain the environment share for rays that miss the bounded world emitter scene.
    float worldWeight = max(0.0, roughnessFade - screenWeight);
    NxrWorldRadiance worldHit = NxrSampleWorldReflection(rayOrigin, ray, normal,
        roughness, trace.z, emitterBounds[0], emitterBounds[1], worldWeight);
    if (screenHit.w <= 0.0 && worldHit.coverage <= 0.0) {
        outputColor = ReflectionMiss(atlas);
        return;
    }

    vec3 fallback = vec3(0.0);
    if (environment.x > 0.0) {
        float lobe = roughness * roughness;
        vec3 direction = NxrReflectionUnit(mix(ray, normal, lobe * lobe));
        direction = NxrEnvironmentBoxDirection(direction, origin, environmentBox[0],
            environmentBox[1].xyz, environmentBox[2].xyz);
        fallback = environment.x * NxrEnvironmentRadiance(
            environmentImage, direction, roughness, environment);
    }
    vec4 original = texelFetch(sceneImage, native, 0);
    vec3 correction = (screenHit.rgb - fallback) * response * (weights.x * screenWeight * original.a);
    float length = screenHit.w;
    if (worldHit.coverage > 0.0) {
        correction += (worldHit.radiance - fallback * worldHit.coverage) *
                      response * (weights.x * worldWeight * original.a);
        float contribution = worldHit.coverage * worldWeight;
        length = mix(worldHit.distance, length, screenWeight / max(screenWeight + contribution, 1e-6));
    }
    if (atlas) {
        float spread = eye.w > 1.0 ? smoothstep(0.20, 0.42, roughness) : 0.0;
        vec3 stable = NxrStableReflection(correction, length, trace.z, origin, normal,
            previousProjection, previousEyeWeight, size, sampleStride, spread);
        outputColor = vec4(stable, 1.0 + length / trace.z);
        return;
    }
    outputColor = vec4(max(original.rgb + correction, vec3(0.0)), original.a);
}
#else
void main() {
    ivec2 size = textureSize(normalImage, 0);
    ivec2 native = ivec2(gl_FragCoord.xy);
    ivec2 pixel = NativePixel(native, size);
    vec4 original = texelFetch(sceneImage, native, 0);
    vec4 surface = texelFetch(normalImage, native, 0);
    vec3 response = NxrScreenSpecular(texelFetch(responseImage, native, 0));
    float depth = texelFetch(depthImage, native, 0).r;
    if (depth >= 1.0 || abs(surface.w) >= 0.72 || NxrReflectionPeak(response) < 0.002) {
        outputColor = original;
        return;
    }
    vec3 position = NxrReflectionPosition(pixel, size, depth, clipToWorld);
    vec3 correction = NxrReconstructReflection(pixel, size, int(weights.w), position,
        NxrReflectionUnit(surface.xyz), eye.xyz, abs(surface.w), response, eye.w > 0.0);
    outputColor = vec4(max(original.rgb + correction, vec3(0.0)), original.a);
}
#endif
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
