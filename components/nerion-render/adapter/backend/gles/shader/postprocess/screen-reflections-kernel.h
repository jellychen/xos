/**
 * @file screen-reflections-kernel.h
 * @brief GLES screen reflections kernel.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_POSTPROCESS_SCREEN_REFLECTIONS_KERNEL_H
#define NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_POSTPROCESS_SCREEN_REFLECTIONS_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Follow a reflected ray through the opaque depth buffer and replace valid IBL hits.
 */
inline constexpr auto kGlesScreenReflectionTools = R"glsl(
ivec2 NativePixel(ivec2 pixel, ivec2 size) {
    return ivec2(pixel.x, size.y - 1 - pixel.y);
}

float RayDepth(vec2 uv, ivec2 size) {
    ivec2 pixel = clamp(ivec2(uv * vec2(size)), ivec2(0, 0), size - 1);
    return texelFetch(depthImage, NativePixel(pixel, size), 0).r;
}

vec3 NxrReflectionUnit(vec3 value) {
    float squared = dot(value, value);
    return squared > 1e-20 ? value * inversesqrt(squared) : vec3(0.0, 0.0, 0.0);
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
inline constexpr auto kGlesScreenReflections = R"glsl(
#ifndef NXR_RENDER_REFLECTION_ENTRY
#define NXR_RENDER_REFLECTION_ENTRY void main()
#define NXR_RENDER_REFLECTION_OUTPUT(color) { outputColor = (color); return; }
#define NXR_RENDER_REFLECTION_PIXEL ivec2(gl_FragCoord.xy)
#define NXR_RENDER_REFLECTION_EXTENT textureSize(normalImage, 0)
#endif
#ifndef NXR_RENDER_SSR_COMPOSITE
vec4 ReflectionMiss(bool atlas) {
    if (!atlas) {
        discard;
    }
    return vec4(0.0, 0.0, 0.0, 0.0);
}

// Return radiance and world distance for the first accepted screen crossing, with its confidence.
vec4 TraceScreenReflection(vec3 rayOrigin, vec3 ray, float bias, float roughness,
                           float roughnessFade, ivec2 size, bool orthographic,
                           int maxSteps, out float confidence) {
    confidence = 0.0;
    vec4 start = NXR_RENDER_REFLECTION_XFORM(worldToClip, vec4(rayOrigin, 1.0));
    vec4 delta = NXR_RENDER_REFLECTION_XFORM(worldToClip, vec4(ray, 0.0));
    float distance = TraceLength(start, delta, orthographic);
    if (distance <= bias) {
        return vec4(0.0, 0.0, 0.0, 0.0);
    }

    // Clip the projected segment to the View before reading its depth pixels.
    vec3 first = Project(start);
    vec4 finish = start + delta * distance;
    vec3 projected = Project(finish) - first;
    vec2 boundary = step(vec2(0.0, 0.0), projected.xy);
    vec2 limits = vec2(
        abs(projected.x) > 1e-6 ? (boundary.x - first.x) / projected.x : 1.0,
        abs(projected.y) > 1e-6 ? (boundary.y - first.y) / projected.y : 1.0);
    float end = clamp(min(limits.x, limits.y), 0.0, 1.0);
    float span = max(abs(projected.x) * float(size.x), abs(projected.y) * float(size.y));
    if (span * end <= 3.0) {
        return vec4(0.0, 0.0, 0.0, 0.0);
    }

    // Skip the source footprint and refine the first plausible front-to-back depth crossing.
    int count = clamp(int(ceil(span * end * 0.5)), 1, maxSteps);
    float skip = 2.0 / span;
    float stride = (end - skip) / float(count);
    float previous = skip;
    vec3 initial = first + projected * skip;
    bool inFront = NxrReflectionSeedInFront(initial.z, RayDepth(initial.xy, size));
    NXR_RENDER_REFLECTION_LOOP
    for (int stepIndex = 1; stepIndex <= count; ++stepIndex) {
        float t = skip + float(stepIndex) * stride;
        vec3 probe = first + projected * t;
        float hitDepth = RayDepth(probe.xy, size);
        if (hitDepth < 1.0 && probe.z >= hitDepth && inFront) {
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
                vec2 sampleUv = vec2(hit.x, 1.0 - hit.y);
                /*
                 * Reject back faces and camera-only glints. The hit's roughness
                 * sets the angular range where its recorded outgoing radiance
                 * can approximate the direction back to this receiver.
                 */
                ivec2 target = min(ivec2(hit.xy * vec2(size)), size - 1);
                vec4 hitSurface = texelFetch(normalImage, NativePixel(target, size), 0);
                vec3 specular = NxrScreenSpecular(texelFetch(responseImage, NativePixel(target, size), 0));
                float gloss = max(specular.x, max(specular.y, specular.z));
                vec3 toCamera = orthographic ? camera.xyz :
                    NxrReflectionUnit(camera.xyz - rayOrigin - ray * (distance * travel));
                float facing = dot(hitSurface.xyz, hitSurface.xyz) > 0.5 ?
                    smoothstep(0.0, 0.18, dot(hitSurface.xyz, -ray)) : 1.0;
                float width = max(0.001, hitSurface.w * hitSurface.w);
                float mismatch = 1.0 + dot(toCamera, ray);
                float glossy = smoothstep(0.08, 0.45, gloss);
                float agreement = 1.0 - glossy * smoothstep(width * width, 8.0 * width * width, mismatch);
                vec4 incoming = textureLod(sceneImage, sampleUv, lod);
                float nearConfidence = smoothstep(2.0, 6.0, span * high);
                confidence = roughnessFade * edge * range * nearConfidence * incoming.a * facing * agreement *
                    (1.0 - smoothstep(trace.w * 0.4, trace.w, thickness));
                return vec4(incoming.rgb / max(incoming.a, 1e-4), distance * travel);
            }
        }
        inFront = probe.z < hitDepth;
        previous = t;
    }
    return vec4(0.0, 0.0, 0.0, 0.0);
}

// Average confidence over the lobe, including misses. Normalize only the conditional
// radiance and hit distance, so a partially visible reflector leaves room for world lighting.
vec4 TraceScreenReflectionLobe(vec3 origin, vec3 incident, vec3 normal, vec3 mirror,
    float bias, float roughness, float roughnessFade, ivec2 size, ivec2 cell, bool orthographic,
    out float confidence, out float worldWeight) {
    int maxSteps = int(weights.y);
    bool traceSurfaces = emitterBounds[1].w > 0.0;
    float sideShare = NxrRoughReflectionShare(
        roughness, dot(-incident, normal), eye.w > 0.0, traceSurfaces);
    confidence = 0.0;
    worldWeight = 0.0;
    vec4 total = vec4(0.0, 0.0, 0.0, 0.0);
    // Once the GGX lobe represents the full reflection, the long mirror trace adds no coverage.
    if (sideShare < 1.0) {
        vec4 center = TraceScreenReflection(origin, mirror, bias, roughness, roughnessFade,
            size, orthographic, maxSteps, confidence);
        worldWeight = max(0.0, roughnessFade - confidence) * (1.0 - sideShare);
        if (sideShare <= 0.0) {
            return center;
        }
        confidence *= 1.0 - sideShare;
        total = center * confidence;
    }

    NxrRoughReflectionLobe lobe = NxrPrepareRoughReflection(-incident, normal, roughness);
    vec2 shift = NxrRoughReflectionShift(uint(cell.x), uint(cell.y), uint(eye.w) - 1u);
    /*
     * Trace missing directions directly against diffuse surfaces. On a nearby
     * floor, equal-area triangle samples cover very different solid angles.
     * Small authored emitters keep the separate area integral below.
     */
    float sampleSum = 0.0;
    float covered = 0.0;
    vec4 accumulated = vec4(0.0, 0.0, 0.0, 0.0);
    int sideSteps = max(8, maxSteps / 4);
    NXR_RENDER_REFLECTION_LOOP
    for (int index = 0; index < NXR_RENDER_ROUGH_REFLECTION_SAMPLES; ++index) {
        vec3 ray = NxrRoughReflectionRay(lobe, incident, shift, index);
        float cosine = dot(ray, normal);
        if (cosine > 0.0) {
            float hitWeight;
            vec4 hit = TraceScreenReflection(origin, ray, bias, roughness * 0.85,
                roughnessFade, size, orthographic, sideSteps, hitWeight);
            float weight = NxrRoughReflectionWeight(cosine, lobe.alpha);
            sampleSum += weight;
            covered += hitWeight * weight;
            accumulated += hit * (hitWeight * weight);
            if (traceSurfaces) {
                NxrWorldRadiance fill = NxrFillReflectionRay(origin, ray, trace.z,
                    emitterBounds[0].xyz, emitterBounds[1].xyz, roughnessFade - hitWeight);
                accumulated += vec4(fill.radiance, fill.distance) * weight;
                covered += fill.coverage * weight;
            }
        }
    }
    float scale = sideShare / max(sampleSum, 1e-6);
    confidence += covered * scale;
    total += accumulated * scale;
    if (!traceSurfaces) {
        worldWeight = max(0.0, roughnessFade - confidence);
    }
    return confidence > 1e-6 ? total / confidence : vec4(0.0, 0.0, 0.0, 0.0);
}

NXR_RENDER_REFLECTION_ENTRY {
    ivec2 size = NXR_RENDER_REFLECTION_EXTENT;
    bool atlas = weights.w > 0.0;
    int sampleStride = max(1, int(weights.w));
    ivec2 grid = NxrReflectionGrid(size, sampleStride);
    ivec2 cell = NativePixel(NXR_RENDER_REFLECTION_PIXEL, grid);
    bool guide = atlas && cell.x >= grid.x;
    ivec2 pixel = NxrReflectionGuidePixel(cell - ivec2(guide ? grid.x : 0, 0), size, sampleStride);
    ivec2 native = NativePixel(pixel, size);
    vec4 surface = texelFetch(normalImage, native, 0);
    if (guide) {
        float depth = texelFetch(depthImage, native, 0).r;
        vec3 position = NxrReflectionPosition(pixel, size, depth, clipToWorld);
        NXR_RENDER_REFLECTION_OUTPUT(NxrReflectionReceiver(position, NxrReflectionUnit(surface.xyz), eye.xyz, depth));
    }
    float roughness = abs(surface.w);
    vec3 response = NxrScreenSpecular(texelFetch(responseImage, native, 0));
    float roughnessFade = NxrReflectionCoverage(roughness, response, eye.w > 0.0);
    if (roughnessFade <= 0.0 || max(response.x, max(response.y, response.z)) < 0.002) {
        NXR_RENDER_REFLECTION_OUTPUT(ReflectionMiss(atlas));
    }

    // Recover the shaded world position and the material's perturbed normal.
    float depth = texelFetch(depthImage, native, 0).r;
    vec2 uv = (vec2(pixel) + 0.5) / vec2(size);
    vec2 ndc = uv * vec2(2.0, -2.0) + vec2(-1.0, 1.0);
    vec4 world = NXR_RENDER_REFLECTION_XFORM(clipToWorld, vec4(ndc, depth, 1.0));
    vec3 origin = world.xyz / world.w;
    vec3 normal = NxrReflectionUnit(surface.xyz);
    bool orthographic = weights.z > 0.0;
    vec3 incident = orthographic ? -camera.xyz : NxrReflectionUnit(origin - camera.xyz);
    vec3 ray = reflect(incident, normal);
    float bias = min(trace.w * 0.1, 0.02);
    vec3 rayOrigin = origin + normal * bias;
    float screenWeight;
    float worldWeight;
    vec4 screenHit = TraceScreenReflectionLobe(rayOrigin, incident, normal, ray, bias,
        roughness, roughnessFade, size, cell, orthographic, screenWeight, worldWeight);
    NxrWorldRadiance worldHit = NxrSampleWorldReflection(rayOrigin, ray, normal,
        roughness, trace.z, emitterBounds[0], emitterBounds[1], worldWeight, eye.w > 0.0);
    if (screenHit.w <= 0.0 && worldHit.coverage <= 0.0) {
        NXR_RENDER_REFLECTION_OUTPUT(ReflectionMiss(atlas));
    }

    vec3 fallback = vec3(0.0, 0.0, 0.0);
    if (environment.x > 0.0) {
        float lobe = roughness * roughness;
        vec3 direction = NxrReflectionUnit(mix(ray, normal, lobe * lobe));
        direction = NxrEnvironmentBoxDirection(direction, origin, environmentBox[0],
            environmentBox[1].xyz, environmentBox[2].xyz);
        fallback = environment.x * NxrEnvironmentRadiance(
            environmentImage, direction, roughness, environment,
            vec4(environment.yz, environmentBox[1].w, environmentBox[2].w));
    }
    vec4 original = texelFetch(sceneImage, native, 0);
    /*
     * A shadowed direction may contribute less than the distant atlas lookup.
     * Replace only energy actually present in the premultiplied camera sample.
     */
    fallback = min(fallback, original.rgb / max(response * original.a, vec3(1e-5, 1e-5, 1e-5)));
    vec3 correction = (screenHit.rgb - fallback) * response * (weights.x * screenWeight * original.a);
    float length = screenHit.w;
    if (worldHit.coverage > 0.0) {
        correction += (worldHit.radiance - fallback * worldHit.coverage) *
                      response * (weights.x * worldWeight * original.a);
        float contribution = worldHit.coverage * worldWeight;
        length = mix(worldHit.distance, length, screenWeight / max(screenWeight + contribution, 1e-6));
    }
    if (atlas) {
        float spread = eye.w > 1.0 ? NxrReflectionSpread(roughness, emitterBounds[1].w > 0.0) : 0.0;
        vec3 stable = NxrStableReflection(correction, length, trace.z, origin, normal,
            previousProjection, previousEyeWeight, size, sampleStride, spread);
        NXR_RENDER_REFLECTION_OUTPUT(vec4(stable, 1.0 + length / trace.z));
    }
    NXR_RENDER_REFLECTION_OUTPUT(vec4(max(original.rgb + correction, vec3(0.0, 0.0, 0.0)), original.a));
}
#else
NXR_RENDER_REFLECTION_ENTRY {
    ivec2 size = NXR_RENDER_REFLECTION_EXTENT;
    ivec2 native = NXR_RENDER_REFLECTION_PIXEL;
    ivec2 pixel = NativePixel(native, size);
    vec4 original = texelFetch(sceneImage, native, 0);
    vec4 surface = texelFetch(normalImage, native, 0);
    vec3 response = NxrScreenSpecular(texelFetch(responseImage, native, 0));
    float depth = texelFetch(depthImage, native, 0).r;
    if (depth >= 1.0 || NxrReflectionPeak(response) < 0.002 ||
        NxrReflectionCoverage(abs(surface.w), response, eye.w > 0.0) <= 0.0) {
        NXR_RENDER_REFLECTION_OUTPUT(original);
    }
    vec3 position = NxrReflectionPosition(pixel, size, depth, clipToWorld);
    vec3 correction = NxrReconstructReflection(pixel, size, int(weights.w), position,
        NxrReflectionUnit(surface.xyz), eye.xyz, abs(surface.w), response, eye.w > 0.0,
        emitterBounds[1].w > 0.0);
    NXR_RENDER_REFLECTION_OUTPUT(vec4(max(original.rgb + correction, vec3(0.0, 0.0, 0.0)), original.a));
}
#endif
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_GLES_SHADER_POSTPROCESS_SCREEN_REFLECTIONS_KERNEL_H
