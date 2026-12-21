/**
 * @file screen-space-reflections.h
 * @brief Traces opaque specular reflection against the Metal color and depth buffers.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_SCREEN_SPACE_REFLECTIONS_H
#define NXR_RENDER_ADAPTER_METAL_SCREEN_SPACE_REFLECTIONS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Opaque lighting buffers shared by the screen-space passes.
 */
inline constexpr auto metalScreenLightingOutputs = R"msl(
struct ScreenSurfaceOutput1 {
    float4 color [[color(0)]];
    float4 normalRoughness [[color(1)]];
    float4 response [[color(2)]];
};

struct ScreenSurfaceOutput2 {
    float4 color [[color(0)]];
    float4 normalRoughness [[color(1)]];
    float4 specular [[color(2)]];
    float4 diffuse [[color(3)]];
};

struct ScreenSurfaceOutput3 {
    float4 color [[color(0)]];
    float4 normalRoughness [[color(1)]];
    float4 response0 [[color(2)]];
    float4 response1 [[color(3)]];
    float4 response2 [[color(4)]];
};
)msl";

/**
 * @brief Bind Metal textures to the common reflection history and reconstruction math.
 */
inline constexpr auto metalReflectionHistoryInputs = R"msl(
#define NXR_RENDER_REFLECTION_ATLAS_PARAMETER texture2d<float> historyAtlas,
#define NXR_RENDER_REFLECTION_COMPOSITE_PARAMETERS texture2d<float> historyAtlas, \
    texture2d<float> normalImage, texture2d<float> responseImage,
#define NXR_RENDER_REFLECTION_COMPOSITE_ARGUMENTS historyAtlas, normalImage, responseImage,
#define NXR_RENDER_REFLECTION_ATLAS(p, size) historyAtlas.read(uint2(p))
#define NXR_RENDER_REFLECTION_SURFACE(p, size) normalImage.read(uint2(p))
#define NXR_RENDER_REFLECTION_RESPONSE(p, size) responseImage.read(uint2(p)).rgb
)msl";

/**
 * @brief Projects world-space rays into the depth buffer and blends confident hits into IBL.
 */
inline constexpr auto metalScreenSpaceReflections = R"msl(
// Matrices, camera and trace limits are constant over the receiving view.
struct ReflectionUniforms {
    float4x4 worldToClip;
    float4x4 clipToWorld;
    float4 camera;
    float4 environment;
    float4 controls; // Near, far, max ray distance, allowed view-space thickness.
    float4 weights;  // Strength, depth sample cap, orthographic mode and atlas stride.
    float4 environmentBox[3];
    float4x4 previousProjection;
    float4 previousEyeWeight;
    float4 eye;
    float4 emitterBounds[2];
};

// The device's depth range is zero-to-one. Convert to distance along the view axis for thickness.
float ScreenEyeDepth(float deviceDepth, float4 controls, bool orthographic) {
    return orthographic ? mix(controls.x, controls.y, deviceDepth)
        : controls.x * controls.y / mix(controls.y, controls.x, deviceDepth);
}

// Perspective clips in eye units. Orthographic projection uses linear device depth.
float ScreenTraceLength(float4 start, float4 delta, float4 controls, bool orthographic) {
    const float depth = orthographic ? start.z : start.w;
    const float direction = orthographic ? delta.z : delta.w;
    const float nearPlane = orthographic ? 0.0 : controls.x;
    const float farPlane = orthographic ? 1.0 : controls.y;
    if (depth < nearPlane || depth > farPlane) {
        return 0.0;
    }
    float distance = controls.z;
    if (direction < 0.0) {
        distance = min(distance, (depth - nearPlane) / -direction);
    } else if (direction > 0.0) {
        distance = min(distance, (farPlane - depth) / direction);
    }
    return distance;
}

// Metal texture coordinates increase down the image.
float3 ScreenProject(float4 clip) {
    return clip.xyz / clip.w * float3(0.5, -0.5, 1.0) + float3(0.5, 0.5, 0.0);
}

float4 ScreenReflectionMiss(bool atlas) {
    if (!atlas) {
        discard_fragment();
    }
    return float4(0.0);
}

// Return radiance and world distance for the first accepted screen crossing, with its confidence.
float4 TraceScreenReflection(constant ReflectionUniforms& view, texture2d<float> sceneColor,
    depth2d<float> sceneDepth, texture2d<float> normals, texture2d<float> responses,
    float3 rayOrigin, float3 ray, float bias, float roughness,
    float roughnessFade, bool orthographic, int maxSteps, thread float& confidence) {
    constexpr sampler nearest(address::clamp_to_edge, filter::nearest);
    constexpr sampler radianceSampler(address::clamp_to_edge, filter::linear, mip_filter::linear);
    confidence = 0.0;
    const float4 start = view.worldToClip * float4(rayOrigin, 1.0);
    const float4 delta = view.worldToClip * float4(ray, 0.0);
    // Clip the forward segment to the near/far planes before the perspective division.
    const float distance = ScreenTraceLength(start, delta, view.controls, orthographic);
    if (distance <= bias) {
        return float4(0.0);
    }
    const float3 first = ScreenProject(start);
    const float4 finish = start + delta * distance;
    const float3 projected = ScreenProject(finish) - first;
    const float2 size = float2(sceneColor.get_width(), sceneColor.get_height());
    // Clip the projected segment to the image. Device depth interpolates linearly along it.
    const float2 boundary = select(float2(0.0), float2(1.0), projected.xy > 0.0);
    const float2 limits = select(float2(1.0), (boundary - first.xy) / projected.xy,
        abs(projected.xy) > 1e-6);
    const float end = clamp(min(limits.x, limits.y), 0.0, 1.0);
    const float span = max(abs(projected.x) * size.x, abs(projected.y) * size.y);
    if (span * end <= 3.0) {
        return float4(0.0);
    }

    // Step in projected pixels, skip the source footprint, and refine a front-to-back depth crossing.
    const int count = clamp(int(ceil(span * end * 0.5)), 1, maxSteps);
    const float skip = 2.0 / span;
    const float stride = (end - skip) / float(count);
    float previous = skip;
    const float3 initial = first + projected * skip;
    bool inFront = NxrReflectionSeedInFront(
        initial.z, sceneDepth.sample(nearest, initial.xy, level(0)));
    for (int stepIndex = 1; stepIndex <= count; ++stepIndex) {
        const float t = skip + float(stepIndex) * stride;
        const float3 point = first + projected * t;
        const float hitDepth = sceneDepth.sample(nearest, point.xy, level(0));
        if (hitDepth < 1.0 && point.z >= hitDepth && inFront) {
            float low = previous;
            float high = t;
            for (int refinement = 0; refinement < 5; ++refinement) {
                const float middle = (low + high) * 0.5;
                const float3 candidate = first + projected * middle;
                if (candidate.z < sceneDepth.sample(nearest, candidate.xy, level(0))) {
                    low = middle;
                } else {
                    high = middle;
                }
            }
            const float3 hit = first + projected * high;
            const float depthAtHit = sceneDepth.sample(nearest, hit.xy, level(0));
            const float hitDistance = ScreenEyeDepth(hit.z, view.controls, orthographic);
            const float thickness = hitDistance - ScreenEyeDepth(depthAtHit, view.controls, orthographic);
            if (depthAtHit < 1.0 && thickness >= 0.0 && thickness < view.controls.w) {
                const float2 border = min(hit.xy, 1.0 - hit.xy);
                const float edge = smoothstep(0.0, 0.065, min(border.x, border.y));
                const float travel = high * start.w / mix(finish.w, start.w, high);
                const float range = 1.0 - smoothstep(0.7, 1.0, travel);
                const float footprint = span * high * roughness * roughness * 0.35;
                const float lod = log2(max(1.0, footprint));
                /*
                 * Reject back faces and camera-only glints. The hit's roughness
                 * sets the angular range where its recorded outgoing radiance
                 * can approximate the direction back to this receiver.
                 */
                const uint2 target = min(uint2(hit.xy * size), uint2(size) - 1u);
                const float4 hitSurface = normals.read(target);
                const float gloss = NxrMaxComponent(responses.read(target).rgb);
                const float3 toCamera = orthographic ? view.camera.xyz :
                    NxrUnit(view.camera.xyz - rayOrigin - ray * (distance * travel));
                float facing = dot(hitSurface.xyz, hitSurface.xyz) > 0.5 ?
                    smoothstep(0.0, 0.18, dot(hitSurface.xyz, -ray)) : 1.0;
                float width = max(0.001, hitSurface.w * hitSurface.w);
                float mismatch = 1.0 + dot(toCamera, ray);
                float glossy = smoothstep(0.08, 0.45, gloss);
                float agreement = 1.0 - glossy * smoothstep(width * width, 8.0 * width * width, mismatch);
                const float4 incoming = sceneColor.sample(radianceSampler, hit.xy, level(lod));
                // The first pixels beyond the origin skip can still contain the receiver's
                // raster footprint. Fade from IBL so near-field hits cannot flicker on thin edges.
                const float nearConfidence = smoothstep(2.0, 6.0, span * high);
                confidence = roughnessFade * edge * range * nearConfidence * incoming.a * facing * agreement *
                    (1.0 - smoothstep(view.controls.w * 0.4, view.controls.w, thickness));
                return float4(incoming.rgb / max(incoming.a, 1e-4), distance * travel);
            }
        }
        inFront = point.z < hitDepth;
        previous = t;
    }
    return float4(0.0);
}

// Average confidence over the lobe, including misses. Only accepted samples contribute
// radiance and hit distance, leaving the unobserved share to the world fallback.
float4 TraceScreenReflectionLobe(constant ReflectionUniforms& view, texture2d<float> sceneColor,
    depth2d<float> sceneDepth, texture2d<float> normals, texture2d<float> responses,
    float3 origin, float3 incident, float3 normal, float3 mirror,
    float bias, float roughness, float roughnessFade, int2 cell, bool orthographic,
    const device float4* records, thread float& confidence, thread float& worldWeight) {
    const int maxSteps = int(view.weights.y);
    const bool traceSurfaces = view.emitterBounds[1].w > 0.0;
    const float sideShare = NxrRoughReflectionShare(
        roughness, dot(-incident, normal), view.eye.w > 0.0, traceSurfaces);
    confidence = 0.0;
    worldWeight = 0.0;
    float4 total(0.0);
    // Once the GGX lobe represents the full reflection, the long mirror trace adds no coverage.
    if (sideShare < 1.0) {
        const float4 center = TraceScreenReflection(view, sceneColor, sceneDepth, normals, responses, origin, mirror,
            bias, roughness, roughnessFade, orthographic, maxSteps, confidence);
        worldWeight = max(0.0, roughnessFade - confidence) * (1.0 - sideShare);
        if (sideShare <= 0.0) {
            return center;
        }
        confidence *= 1.0 - sideShare;
        total = center * confidence;
    }

    const auto lobe = NxrPrepareRoughReflection(-incident, normal, roughness);
    const float2 shift = NxrRoughReflectionShift(uint(cell.x), uint(cell.y), uint(view.eye.w) - 1u);
    /*
     * Trace missing directions directly against diffuse surfaces. On a nearby
     * floor, equal-area triangle samples cover very different solid angles.
     * Small authored emitters keep the separate area integral below.
     */
    float sampleSum = 0.0;
    float covered = 0.0;
    float4 accumulated = float4(0.0, 0.0, 0.0, 0.0);
    const int sideSteps = max(8, maxSteps / 4);
    for (int index = 0; index < NXR_RENDER_ROUGH_REFLECTION_SAMPLES; ++index) {
        const float3 ray = NxrRoughReflectionRay(lobe, incident, shift, index);
        float cosine = dot(ray, normal);
        if (cosine > 0.0) {
            float hitWeight;
            const float4 hit = TraceScreenReflection(view, sceneColor, sceneDepth, normals, responses, origin, ray,
                bias, roughness * 0.85, roughnessFade, orthographic, sideSteps, hitWeight);
            float weight = NxrRoughReflectionWeight(cosine, lobe.alpha);
            sampleSum += weight;
            covered += hitWeight * weight;
            accumulated += hit * (hitWeight * weight);
            if (traceSurfaces) {
                NxrWorldRadiance fill = NxrFillReflectionRay(records, origin, ray, view.controls.z,
                    view.emitterBounds[0].xyz, view.emitterBounds[1].xyz, roughnessFade - hitWeight);
                accumulated += float4(fill.radiance, fill.distance) * weight;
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
    return confidence > 1e-6 ? total / confidence : float4(0.0);
}

fragment float4 ScreenReflectionFragment(Varying in [[stage_in]],
    constant ReflectionUniforms& view [[buffer(0)]],
    const device float4* records [[buffer(1)]],
    texture2d<float> sceneColor [[texture(0)]], depth2d<float> sceneDepth [[texture(1)]],
    texture2d<float> normalRoughness [[texture(2)]], texture2d<float> specularResponse [[texture(3)]],
    texture2d<float> environment [[texture(4)]], texture2d<float> historyAtlas [[texture(5)]],
    sampler environmentSampler [[sampler(0)]]) {
    constexpr sampler nearest(address::clamp_to_edge, filter::nearest);
    const bool atlas = view.weights.w > 0.0;
    const int sampleStride = max(1, int(view.weights.w));
    const int2 extent = int2(sceneColor.get_width(), sceneColor.get_height());
    const int2 grid = NxrReflectionGrid(extent, sampleStride);
    const int2 cell = int2(in.position.xy);
    const bool guide = atlas && cell.x >= grid.x;
    const uint2 pixel = uint2(NxrReflectionGuidePixel(
        cell - int2(guide ? grid.x : 0, 0), extent, sampleStride));
    const float4 surface = normalRoughness.read(pixel);
    if (guide) {
        const float depth = sceneDepth.read(pixel);
        const float3 position = NxrReflectionPosition(int2(pixel), extent, depth, view.clipToWorld);
        return NxrReflectionReceiver(position, NxrUnit(surface.xyz), view.eye.xyz, depth);
    }
    const float roughness = abs(surface.w);
    const float3 response = specularResponse.read(pixel).rgb;
    const float roughnessFade = NxrReflectionCoverage(roughness, response, view.eye.w > 0.0);
    if (roughnessFade <= 0.0 || NxrMaxComponent(response) < 0.002) {
        return ScreenReflectionMiss(atlas);
    }

    // Reconstruct the shaded pixel in world space. The normal includes the material's normal map.
    const float2 uv = atlas ? (float2(pixel) + 0.5) / float2(extent) : in.uv;
    const float depth = sceneDepth.sample(nearest, uv, level(0));
    const float2 ndc = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float4 world = view.clipToWorld * float4(ndc, depth, 1.0);
    const float3 origin = world.xyz / world.w;
    const float3 normal = NxrUnit(surface.xyz);
    const bool orthographic = view.weights.z > 0.0;
    const float3 incident = orthographic ? -view.camera.xyz : NxrUnit(origin - view.camera.xyz);
    const float3 ray = reflect(incident, normal);
    const float bias = min(view.controls.w * 0.1, 0.02);
    const float3 rayOrigin = origin + normal * bias;
    float screenWeight;
    float worldWeight;
    const float4 screenHit = TraceScreenReflectionLobe(view, sceneColor, sceneDepth,
        normalRoughness, specularResponse, rayOrigin,
        incident, normal, ray, bias, roughness, roughnessFade, cell, orthographic, records,
        screenWeight, worldWeight);
    const NxrWorldRadiance worldHit = NxrSampleWorldReflection(records, rayOrigin, ray, normal,
        roughness, view.controls.z, view.emitterBounds[0], view.emitterBounds[1], worldWeight,
        view.eye.w > 0.0);
    if (screenHit.w <= 0.0 && worldHit.coverage <= 0.0) {
        return ScreenReflectionMiss(atlas);
    }

    float3 fallback(0.0);
    if (view.environment.x > 0.0) {
        const float lobe = roughness * roughness;
        const float3 rayDirection = NxrUnit(mix(ray, normal, lobe * lobe));
        const float3 direction = NxrEnvironmentBoxDirection(
            rayDirection, origin, view.environmentBox[0],
            view.environmentBox[1].xyz, view.environmentBox[2].xyz);
        fallback = view.environment.x * NxrEnvironmentRadiance(
            environment, environmentSampler, direction, roughness, view.environment,
            float4(view.environment.yz, view.environmentBox[1].w, view.environmentBox[2].w));
    }
    const float4 original = sceneColor.read(pixel);
    /*
     * A shadowed direction may contribute less than the distant atlas lookup.
     * Replace only energy actually present in the premultiplied camera sample.
     */
    fallback = min(fallback, original.rgb / max(response * original.a, float3(1e-5)));
    float3 correction = (screenHit.rgb - fallback) * response *
                        (view.weights.x * screenWeight * original.a);
    float length = screenHit.w;
    if (worldHit.coverage > 0.0) {
        correction += (worldHit.radiance - fallback * worldHit.coverage) *
                      response * (view.weights.x * worldWeight * original.a);
        const float contribution = worldHit.coverage * worldWeight;
        length = mix(worldHit.distance, length, screenWeight / max(screenWeight + contribution, 1e-6));
    }
    if (atlas) {
        const float spread = view.eye.w > 1.0 ? NxrReflectionSpread(roughness, view.emitterBounds[1].w > 0.0) : 0.0;
        const float3 stable = NxrStableReflection(historyAtlas, correction, length,
            view.controls.z, origin, normal, view.previousProjection,
            view.previousEyeWeight, extent, sampleStride, spread);
        return float4(stable, 1.0 + length / view.controls.z);
    }
    return float4(max(original.rgb + correction, float3(0.0)), original.a);
}

fragment float4 ScreenReflectionResolveFragment(Varying in [[stage_in]],
    constant ReflectionUniforms& view [[buffer(0)]],
    texture2d<float> sceneColor [[texture(0)]], depth2d<float> sceneDepth [[texture(1)]],
    texture2d<float> normalRoughness [[texture(2)]], texture2d<float> specularResponse [[texture(3)]],
    texture2d<float> atlas [[texture(5)]]) {
    const uint2 pixel = uint2(in.position.xy);
    const float4 original = sceneColor.read(pixel);
    const float4 surface = normalRoughness.read(pixel);
    const float3 response = specularResponse.read(pixel).rgb;
    const float depth = sceneDepth.read(pixel);
    if (depth >= 1.0 || NxrReflectionPeak(response) < 0.002 ||
        NxrReflectionCoverage(abs(surface.w), response, view.eye.w > 0.0) <= 0.0) {
        return original;
    }
    const int2 extent = int2(sceneColor.get_width(), sceneColor.get_height());
    const float3 position = NxrReflectionPosition(int2(pixel), extent, depth, view.clipToWorld);
    const float3 correction = NxrReconstructReflection(atlas, normalRoughness, specularResponse,
        int2(pixel), extent, int(view.weights.w), position, NxrUnit(surface.xyz),
        view.eye.xyz, abs(surface.w), response, view.eye.w > 0.0,
        view.emitterBounds[1].w > 0.0);
    return float4(max(original.rgb + correction, float3(0.0)), original.a);
}

#undef NXR_RENDER_REFLECTION_ATLAS_PARAMETER
#undef NXR_RENDER_REFLECTION_COMPOSITE_PARAMETERS
#undef NXR_RENDER_REFLECTION_COMPOSITE_ARGUMENTS
#undef NXR_RENDER_REFLECTION_ATLAS
#undef NXR_RENDER_REFLECTION_SURFACE
#undef NXR_RENDER_REFLECTION_RESPONSE
)msl";

}  // namespace XOS::Nerion::Detail
#endif
