/**
 * @file ssr-shader.h
 * @brief Vulkan SSR shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_SSR_SHADER_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_SSR_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Trace screen-space rays and return straight reflected color with hit opacity.
 */
inline constexpr auto kVulkanSsrShaderCore = R"glsl(
float4 NxrSsrTrace(float2 start, int2 extent, float4 projection, float4 camera,
                  float4 ray, float4 settings, bool selective NXR_RENDER_OCCLUSION_INPUT_PARAMETER) {
    if (ray.x <= 0.0) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    float2 resolution = settings.xy;
    float2 centerUv = start / resolution;
    int2 center = NxrSaoPixel(centerUv, extent);
    if (selective && !NxrSsrReceives(center, extent NXR_RENDER_SSR_MASK_ARGUMENT)) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    float centerDepth = NxrOcclusionReadDepth(center, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
    if (centerDepth >= 1.0) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    // Reconstruct the surface and clip perspective rays that would pass behind the near plane.
    float3 origin = NxrSaoPosition(centerUv, centerDepth, projection, camera);
    float3 normal = NxrOcclusionReadNormal(center, extent NXR_RENDER_OCCLUSION_NORMAL_ARGUMENT);
    bool parallel = camera.z > 0.0;
    float3 incident = parallel ? float3(0.0, 0.0, -1.0) : normalize(origin);
    float facing = dot(-incident, normal);
    if (facing <= 1e-6) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }
    float3 direction = reflect(incident, normal);
    float lengthLimit = ray.y / facing;
    if (!parallel && direction.z > 0.0) {
        lengthLimit = min(lengthLimit, (-camera.x - origin.z) / direction.z);
    }
    float3 end = origin + direction * lengthLimit;
    float w = parallel ? 1.0 : -end.z;
    float2 endPixel = ((end.xy * projection.xy / w + projection.zw) * 0.5 + 0.5) * resolution;
    float2 span = endPixel - start;
    float pixels = max(abs(span.x), abs(span.y));
    if (pixels <= 1.0) {
        return float4(0.0, 0.0, 0.0, 0.0);
    }

    // Step one pixel along the dominant screen axis. Interpolate reciprocal Z for a perspective ray.
    float2 stride = span / pixels;
    float fractionStep = 1.0 / pixels;
    float fraction = fractionStep;
    float limit = min(pixels, length(resolution));
    float3 rayNormal = normalize(direction);
    for (float index = 1.0; index < limit; index += 1.0, fraction += fractionStep) {
        float2 xy = start + stride * index;
        if (xy.x < 0.0 || xy.y < 0.0 || xy.x >= resolution.x || xy.y >= resolution.y) {
            break;
        }
        float2 uv = xy / resolution;
        int2 pixel = NxrSaoPixel(uv, extent);
        float depth = NxrOcclusionReadDepth(pixel, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
        if (depth >= 1.0) {
            continue;
        }
        float z = NxrSsaoEyeZ(depth, camera);
        float rayZ = parallel ? mix(origin.z, end.z, fraction)
                              : 1.0 / mix(1.0 / origin.z, 1.0 / end.z, fraction);
        if (rayZ > z) {
            continue;
        }

        // The pixel-size floor is three sample columns at this depth. It prevents false gaps
        // between silhouette texels when a reduced-resolution trace is requested.
        float3 delta = NxrSaoPosition(uv, depth, projection, camera) - origin;
        float tolerance = max(ray.z, 6.0 * (parallel ? 1.0 : -z) / (resolution.x * projection.x));
        if (ray.w == 0.0 && length(cross(delta, rayNormal)) > tolerance) {
            continue;
        }
        float3 hitNormal = NxrOcclusionReadNormal(pixel, extent NXR_RENDER_OCCLUSION_NORMAL_ARGUMENT);
        float distance = dot(delta, normal);
        if (dot(direction, hitNormal) >= 0.0 || distance > ray.y) {
            // A back-facing receiver still blocks the ray, so stop rather than tracing through it.
            break;
        }
        float opacity = ray.x;
        if (settings.z > 0.0) {
            float fade = 1.0 - distance / ray.y;
            opacity *= fade * fade;
        }
        if (settings.w > 0.0) {
            opacity *= (dot(incident, direction) + 1.0) * 0.5;
        }
        float3 color = NxrOcclusionReadColor(pixel, extent NXR_RENDER_OCCLUSION_COLOR_ARGUMENT).rgb;
        return float4(color, opacity);
    }
    return float4(0.0, 0.0, 0.0, 0.0);
}

float4 NxrGeometryPost(float2 rasterPoint, int2 extent, float4 projection, float4 camera,
                      float4 effect, float4 extra, float4 rotation, float4 eye,
                      float4 minimum, float4 maximum NXR_RENDER_OCCLUSION_INPUT_PARAMETER) {
    if (camera.w == 7.0) {
        return NxrSsrTrace(rasterPoint, extent, projection, camera, effect, extra, rotation.x > 0.0
            NXR_RENDER_OCCLUSION_INPUT_ARGUMENT);
    }
    int2 pixel = int2(rasterPoint);
    if (camera.w == 8.0) {
        float depth = NxrOcclusionReadDepth(pixel, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
        return depth < 1.0 ? NxrOcclusionReadColor(pixel, extent NXR_RENDER_OCCLUSION_COLOR_ARGUMENT)
                           : float4(0.0, 0.0, 0.0, 0.0);
    }
    float value = NxrOcclusionValue(pixel, extent, projection, camera, effect, extra, rotation,
        eye, minimum, maximum NXR_RENDER_OCCLUSION_INPUT_ARGUMENT);
    return float4(value, value, value, 1.0);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_SSR_SHADER_H
