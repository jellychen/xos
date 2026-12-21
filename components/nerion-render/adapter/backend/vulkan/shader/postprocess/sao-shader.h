/**
 * @file sao-shader.h
 * @brief Vulkan SAO shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_SAO_SHADER_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_SAO_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Reconstruct occluder positions and stop blurred samples independently at depth edges.
 */
inline constexpr auto kVulkanSaoShaderCore = R"glsl(
float3 NxrSaoPosition(float2 uv, float depth, float4 projection, float4 camera) {
    float z = NxrSsaoEyeZ(depth, camera);
    float clipW = camera.z > 0.0 ? 1.0 : -z;
    return float3((uv * 2.0 - 1.0 - projection.zw) * clipW / projection.xy, z);
}

int2 NxrSaoPixel(float2 uv, int2 extent) {
    return min(int2(clamp(uv, float2(0.0, 0.0), float2(1.0, 1.0)) * float2(extent)), extent - 1);
}

float NxrSaoValue(int2 pixel, int2 extent, float3 packedNormal, float4 projection,
                  float4 camera, float4 spiral, float minResolution
                  NXR_RENDER_OCCLUSION_DEPTH_PARAMETER) {
    float depth = NxrOcclusionReadDepth(pixel, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
    if (depth >= 0.999999 || spiral.x <= 0.0 || spiral.w <= 0.0) {
        return 1.0;
    }
    float2 uv = (float2(pixel) + 0.5) / float2(extent);
    float3 position = NxrSaoPosition(uv, depth, projection, camera);
    float3 normal = packedNormal * 2.0 - 1.0;

    // Use the reference phase at this pixel and visit seven samples across four rings.
#ifdef NXR_RENDER_SAO_SEED_PHASE
    float phase = NXR_RENDER_SAO_SEED_PHASE(pixel, extent);
#else
    float phase = dot(uv, float2(12.9898, 78.233));
    phase -= floor(phase / 3.141592653589793) * 3.141592653589793;
#endif
    float seed = sin(phase) * 43758.5453;
    float angle = (seed - floor(seed)) * 6.283185307179586;
    float2 stride = (spiral.x / 7.0) / float2(extent);
    float2 radius = stride;
    float sum = 0.0;
    float samples = 0.0;
    for (int i = 0; i < 7; ++i) {
        float2 sampleUv = uv + float2(cos(angle), sin(angle)) * radius;
        radius += stride;
        angle += 3.590391604102621;
        float otherDepth = NxrOcclusionReadDepth(NxrSaoPixel(sampleUv, extent), extent
            NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
        if (otherDepth < 0.999999) {
            float3 delta = NxrSaoPosition(sampleUv, otherDepth, projection, camera) - position;
            float distance = spiral.z * length(delta);
            if (distance > 0.0) {
                float term = (dot(normal, delta) - minResolution) / distance - spiral.y;
                sum += max(term, 0.0) / (1.0 + distance * distance);
            }
            samples += 1.0;
        }
    }
    return samples > 0.0 ? 1.0 - spiral.w * (sum / samples) : 1.0;
}

float NxrSaoBlur(int2 pixel, int2 extent, float4 camera, float4 blur
                 NXR_RENDER_OCCLUSION_INPUT_PARAMETER) {
    float center = NxrOcclusionReadDepth(pixel, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT);
    if (center >= 0.999999) {
        return 1.0;
    }
    float centerZ = NxrSsaoEyeZ(center, camera);
    int2 axis = camera.w == 3.0 ? int2(0, 1) : int2(1, 0);
    float sum = NxrOcclusionReadColor(pixel, extent NXR_RENDER_OCCLUSION_COLOR_ARGUMENT).r;
    float weights = 1.0;
    float weight = 1.0;
    float ratio = blur.y;
    float ratioStep = ratio * ratio;
    bool forward = true;
    bool backward = true;
    for (int i = 1; i <= int(blur.x) && (forward || backward); ++i) {
        // Consecutive Gaussian weight ratios differ by a constant. Advance them with
        // multiplication so blur does not evaluate an exponential for every neighboring pixel.
        weight *= ratio;
        ratio *= ratioStep;
        int2 offset = axis * i;
        if (forward) {
            int2 neighbor = clamp(pixel + offset, int2(0, 0), extent - 1);
            float z = NxrSsaoEyeZ(NxrOcclusionReadDepth(neighbor, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT), camera);
            forward = abs(z - centerZ) <= blur.z;
            if (forward) {
                sum += weight * NxrOcclusionReadColor(neighbor, extent NXR_RENDER_OCCLUSION_COLOR_ARGUMENT).r;
                weights += weight;
            }
        }
        if (backward) {
            int2 neighbor = clamp(pixel - offset, int2(0, 0), extent - 1);
            float z = NxrSsaoEyeZ(NxrOcclusionReadDepth(neighbor, extent NXR_RENDER_OCCLUSION_DEPTH_ARGUMENT), camera);
            backward = abs(z - centerZ) <= blur.z;
            if (backward) {
                sum += weight * NxrOcclusionReadColor(neighbor, extent NXR_RENDER_OCCLUSION_COLOR_ARGUMENT).r;
                weights += weight;
            }
        }
    }
    return sum / weights;
}

)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_SAO_SHADER_H
