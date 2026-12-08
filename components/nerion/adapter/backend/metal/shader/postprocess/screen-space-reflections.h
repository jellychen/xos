/**
 * @file screen-space-reflections.h
 * @brief Traces opaque specular reflection against the Metal color and depth buffers.
 */

#ifndef NXR_ADAPTER_METAL_SCREEN_SPACE_REFLECTIONS_H
#define NXR_ADAPTER_METAL_SCREEN_SPACE_REFLECTIONS_H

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
    float4 weights;  // Strength, depth sample cap, and orthographic mode.
    float4 environmentBox[3];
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

fragment float4 ScreenReflectionFragment(Varying in [[stage_in]],
    constant ReflectionUniforms& view [[buffer(0)]],
    texture2d<float> sceneColor [[texture(0)]], depth2d<float> sceneDepth [[texture(1)]],
    texture2d<float> normalRoughness [[texture(2)]], texture2d<float> specularResponse [[texture(3)]],
    texture2d<float> environment [[texture(4)]], sampler environmentSampler [[sampler(0)]]) {
    constexpr sampler nearest(address::clamp_to_edge, filter::nearest);
    constexpr sampler radianceSampler(address::clamp_to_edge, filter::linear, mip_filter::linear);
    const uint2 pixel = uint2(in.position.xy);
    const float4 surface = normalRoughness.read(pixel);
    const float roughness = abs(surface.w);
    const float roughnessFade = 1.0 - smoothstep(0.28, 0.72, roughness);
    if (roughnessFade <= 0.0) {
        discard_fragment();
        return float4(0.0);
    }
    const float3 response = specularResponse.read(pixel).rgb;
    if (NxrMaxComponent(response) < 0.002) {
        discard_fragment();
        return float4(0.0);
    }

    // Reconstruct the shaded pixel in world space. The normal includes the material's normal map.
    const float depth = sceneDepth.sample(nearest, in.uv, level(0));
    const float2 ndc = in.uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    const float4 world = view.clipToWorld * float4(ndc, depth, 1.0);
    const float3 origin = world.xyz / world.w;
    const float3 normal = NxrUnit(surface.xyz);
    const bool orthographic = view.weights.z > 0.0;
    const float3 incident = orthographic ? -view.camera.xyz : NxrUnit(origin - view.camera.xyz);
    const float3 ray = reflect(incident, normal);
    const float bias = min(view.controls.w * 0.1, 0.02);
    const float4 start = view.worldToClip * float4(origin + normal * bias, 1.0);
    const float4 delta = view.worldToClip * float4(ray, 0.0);
    // Clip the forward segment to the near/far planes before the perspective division.
    const float distance = ScreenTraceLength(start, delta, view.controls, orthographic);
    if (distance <= bias) {
        discard_fragment();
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
        discard_fragment();
        return float4(0.0);
    }

    // Step in projected pixels, skip the source footprint, and refine a front-to-back depth crossing.
    const int count = clamp(int(ceil(span * end * 0.5)), 1, int(view.weights.y));
    const float skip = 2.0 / span;
    const float stride = (end - skip) / float(count);
    float previous = skip;
    const float3 initial = first + projected * skip;
    bool inFront = initial.z < sceneDepth.sample(nearest, initial.xy, level(0));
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
                const float4 incoming = sceneColor.sample(radianceSampler, hit.xy, level(lod));
                // The first pixels beyond the origin skip can still contain the receiver's
                // raster footprint. Fade from IBL so near-field hits cannot flicker on thin edges.
                const float nearConfidence = smoothstep(2.0, 6.0, span * high);
                const float confidence = roughnessFade * edge * range * nearConfidence * incoming.a *
                    (1.0 - smoothstep(view.controls.w * 0.4, view.controls.w, thickness));
                float3 fallback(0.0);
                if (view.environment.x > 0.0) {
                    const float cosineLobe = roughness * roughness;
                    const float3 rayDirection = NxrUnit(mix(ray, normal, cosineLobe * cosineLobe));
                    const float3 direction = NxrEnvironmentBoxDirection(
                        rayDirection, origin, view.environmentBox[0],
                        view.environmentBox[1].xyz, view.environmentBox[2].xyz);
                    fallback = view.environment.x * NxrEnvironmentRadiance(
                        environment, environmentSampler, direction, roughness, view.environment);
                }
                // Exchange the split-sum environment specular for traced radiance on valid hits.
                const float4 original = sceneColor.read(pixel);
                const float3 correction = (incoming.rgb / max(incoming.a, 1e-4) - fallback) *
                    response * (view.weights.x * confidence * original.a);
                return float4(max(original.rgb + correction, float3(0.0)), original.a);
            }
        }
        inFront = point.z < hitDepth;
        previous = t;
    }
    discard_fragment();
    return float4(0.0);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
