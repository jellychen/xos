/**
 * @file gtao-shader.h
 * @brief Vulkan GTAO shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_GTAO_SHADER_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_GTAO_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Evaluate ground-truth ambient occlusion in view space and filter its visibility.
 */
inline constexpr auto kVulkanGtaoShaderCore = R"glsl(
// Packed red and green channels of the r187 five-by-five magic-square orientation tile.
NXR_RENDER_GTAO_NOISE_BEGIN
    0xe12eu, 0xd6dcu, 0x28dcu, 0x1d2eu, 0x3418u,
    0xbcefu, 0x13c3u, 0x06a6u, 0x5008u, 0xf249u,
    0x7fffu, 0x0087u, 0x6f01u, 0xfc67u, 0x9ffau,
    0x0267u, 0x8f01u, 0xfe87u, 0xf8a6u, 0x5ffau,
    0xae08u, 0xca18u, 0xebc3u, 0x42efu, 0x0c49u
NXR_RENDER_GTAO_NOISE_END

float3 NxrGtaoUnit(float3 direction) {
    float squared = dot(direction, direction);
    return squared > 0.0 ? direction * inversesqrt(squared) : float3(0.0, 0.0, 0.0);
}

float NxrGtaoHorizon(float3 position, float3 origin, float3 toEye, int2 extent,
                     float4 projection, float4 camera, float thickness
                     NXR_RENDER_OCCLUSION_DEPTH_PARAMETER) {
    // Reconstruct xy along the original sample ray even if depth clamps at the target edge.
    float w = camera.z > 0.0 ? 1.0 : -position.z;
    float2 uv = (position.xy * projection.xy / w + projection.zw) * 0.5 + 0.5;
    float depth = NxrOcclusionReadDepth(NxrSaoPixel(uv, extent), extent
        NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
    float3 delta = NxrSaoPosition(uv, depth, projection, camera) - origin;
    return abs(delta.z) < thickness ? dot(toEye, NxrGtaoUnit(delta)) : -1.0;
}

float NxrGtaoValue(int2 pixel, int2 extent, float3 normal, float4 projection,
                   float4 camera, float4 search, float4 settings, float4 rotation, float4 eye,
                   float3 minimum, float3 maximum
                   NXR_RENDER_OCCLUSION_DEPTH_PARAMETER) {
    float depth = NxrOcclusionReadDepth(pixel, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
    if (depth >= 1.0) {
        return 1.0;
    }
    float2 uv = (float2(pixel) + 0.5) / float2(extent);
    float3 origin = NxrSaoPosition(uv, depth, projection, camera);
    float3 toEye = camera.z > 0.0 ? float3(0.0, 0.0, 1.0) : NxrGtaoUnit(-origin);
    float radius = search.x;
    if (settings.z > 0.0) {
        float w = camera.z > 0.0 ? 1.0 : -origin.z;
        radius *= (200.0 / float(extent.x)) * w / projection.x;
    }
    float distanceToBox = 0.0;
    if (eye.w > 0.0) {
        // Rotate by the guide camera's quaternion and measure distance outside the world box.
        float3 twist = 2.0 * cross(rotation.xyz, origin);
        float3 world = origin + rotation.w * twist + cross(rotation.xyz, twist) + eye.xyz;
        distanceToBox = length(max(float3(0.0, 0.0, 0.0), max(minimum - world, world - maximum)));
        if (distanceToBox > radius) {
            return 1.0;
        }
    }
    uint packedDirection = nxrGtaoNoise[(pixel.x % 5) + 5 * (pixel.y % 5)];
    float2 jitter = float2(float(packedDirection & 255u), float(packedDirection >> 8u));
    jitter = normalize(jitter * (2.0 / 255.0) - 1.0);
    float2 perpendicular = float2(-jitter.y, jitter.x);
    int slices = settings.y < 30.0 ? 3 : 5;
    int steps = (int(settings.y) + slices - 1) / slices;
    float sum = 0.0;
    for (int slice = 0; slice < slices; ++slice) {
        // The lateral basis points toward the camera's eye ray for each slice, even off axis.
        float angle = float(slice) * 3.141592653589793 / float(slices);
        float3 axis = NxrGtaoUnit(float3(jitter * cos(angle) + perpendicular * sin(angle), 0.0));
        float3 lateral = NxrGtaoUnit(cross(axis, toEye));
        float3 tangent = cross(lateral, toEye);
        float3 surface = NxrGtaoUnit(normal - lateral * dot(normal, lateral));
        float cosine = dot(toEye, cross(surface, lateral));
        float2 horizon = float2(cosine, -cosine);
        for (int step = 0; step < steps; ++step) {
            // Probe both sides and progressively discount outward steps to control haloing.
            float stride = radius * pow(float(step + 1) / float(steps), search.y);
            float3 delta = axis * stride;
            float2 candidate = float2(
                NxrGtaoHorizon(origin + delta, origin, toEye, extent, projection, camera,
                    search.z NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT),
                NxrGtaoHorizon(origin - delta, origin, toEye, extent, projection, camera,
                    search.z NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT));
            float weight = mix(1.0, 2.0 / float(step + 2), search.w);
            horizon += max((candidate - horizon) * weight, float2(0.0, 0.0));
        }
        // Integrate the cosine-weighted remaining arc and project it onto the surface normal.
        horizon = clamp(horizon, float2(-1.0, -1.0), float2(1.0, 1.0));
        float2 sine = sqrt(max(float2(0.0, 0.0), 1.0 - horizon * horizon));
        float2 arc = acos(horizon) - sine * horizon;
        float normalTangent = dot(surface, tangent);
        float normalEye = dot(surface, toEye);
        sum += 0.5 * (normalTangent * (arc.y - arc.x) + normalEye * (2.0 - dot(horizon, horizon)));
    }
    float visibility = clamp(sum / float(slices), 0.0, 1.0);
    if (distanceToBox > 0.0) {
        visibility = mix(visibility, 1.0, smoothstep(0.0, radius, distanceToBox));
    }
    return pow(visibility, settings.x);
}

float NxrGtaoNoisePhase(int2 pixel) {
    // A periodic integer hash supplies a stable phase without allocating a per-device noise texture.
    uint value = uint((pixel.x & 63) + 64 * (pixel.y & 63));
    value = (value ^ (value >> 16u)) * 0x7feb352du;
    value = (value ^ (value >> 15u)) * 0x846ca68bu;
    value ^= value >> 16u;
    return float(value & 255u) * (6.283185307179586 / 255.0);
}

float NxrGtaoDenoise(int2 pixel, int2 extent, float4 projection, float4 camera,
                     float4 filterSettings, float4 distribution NXR_RENDER_OCCLUSION_INPUT_PARAMETER) {
    float depth = NxrOcclusionReadDepth(pixel, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
    if (depth >= 1.0) {
        return 1.0;
    }
    float2 resolution = float2(extent);
    float2 uv = (float2(pixel) + 0.5) / resolution;
    float3 origin = NxrSaoPosition(uv, depth, projection, camera);
    float3 normal = NxrOcclusionReadNormal(pixel, extent NXR_RENDER_OCCLUSION_NORMAL_ARGUMENT);
    float center = NxrOcclusionReadColor(pixel, extent NXR_RENDER_OCCLUSION_COLOR_ARGUMENT).r;
    float phase = NxrGtaoNoisePhase(pixel);
    float s = sin(phase);
    float c = cos(phase);
    float sum = center;
    float weights = 1.0;
    int taps = int(distribution.z);
    for (int tap = 0; tap < taps; ++tap) {
        float angle = 6.283185307179586 * distribution.x * float(tap) / float(taps);
        float rho = pow(float(tap) / float(max(taps - 1, 1)), distribution.y);
        float2 offset = float2(cos(angle), sin(angle)) * (1.0 + rho * (filterSettings.w - 1.0));
        offset /= resolution;
        float2 sampleUv = uv + float2(s * (offset.x + offset.y), c * (offset.y - offset.x));
        int2 samplePixel = NxrSaoPixel(sampleUv, extent);
        float sampleDepth = NxrOcclusionReadDepth(samplePixel, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
        float3 sampleNormal = NxrOcclusionReadNormal(samplePixel, extent NXR_RENDER_OCCLUSION_NORMAL_ARGUMENT);
        float cosine = max(dot(normal, sampleNormal), 0.0);
        float3 neighbor = NxrSaoPosition(sampleUv, sampleDepth, projection, camera);
        float planeGap = abs(dot(origin - neighbor, normal));
        float depthWeight = max(1.0 - planeGap * filterSettings.y, 0.0);
        if (depthWeight > 0.0 && (cosine > 0.0 || filterSettings.z == 0.0)) {
            // Only fetch filtered radiance after the cheaper geometry weights accept the tap.
            float sampleValue = NxrOcclusionSampleColor(sampleUv NXR_RENDER_OCCLUSION_COLOR_ARGUMENT);
            float lumaWeight = max(1.0 - abs(sampleValue - center) * filterSettings.x, 0.0);
            float normalWeight = filterSettings.z == 0.0 ? 1.0 : pow(cosine, filterSettings.z);
            float weight = normalWeight * depthWeight * lumaWeight;
            sum += weight * sampleValue;
            weights += weight;
        }
    }
    return sum / weights;
}

float NxrOcclusionValue(int2 pixel, int2 extent, float4 projection, float4 camera,
                         float4 effect, float4 extra, float4 rotation, float4 eye,
                         float4 minimum, float4 maximum NXR_RENDER_OCCLUSION_INPUT_PARAMETER) {
    if (camera.w == 6.0) {
        return NxrGtaoDenoise(pixel, extent, projection, camera, effect, extra
            NXR_RENDER_OCCLUSION_INPUT_ARGUMENT);
    }
    if (camera.w == 5.0) {
        float3 normal = NxrOcclusionReadNormal(pixel, extent NXR_RENDER_OCCLUSION_NORMAL_ARGUMENT);
        return NxrGtaoValue(pixel, extent, normal, projection, camera, effect, extra,
            rotation, eye, minimum.xyz, maximum.xyz
            NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
    }
    if (camera.w >= 3.0) {
        return NxrSaoBlur(pixel, extent, camera, effect NXR_RENDER_OCCLUSION_INPUT_ARGUMENT);
    }
    float3 normal = NxrOcclusionReadColor(pixel, extent NXR_RENDER_OCCLUSION_COLOR_ARGUMENT).rgb;
    if (camera.w == 2.0) {
        return NxrSaoValue(pixel, extent, normal, projection, camera, effect, extra.x
            NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
    }
    return NxrSsaoValue(pixel, extent, normal, projection, camera, effect
        NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_GTAO_SHADER_H
