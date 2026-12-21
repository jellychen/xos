/**
 * @file indirect-history-shading.h
 * @brief Vulkan indirect history shader.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_INDIRECT_HISTORY_SHADING_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_INDIRECT_HISTORY_SHADING_H

namespace XOS::Nerion::Detail {

/**
 * @brief Merge compatible history after spatial filtering and record next frame's receiver plane.
 */
inline constexpr auto kVulkanIndirectHistoryKernel = R"glsl(
#ifndef NXR_RENDER_HISTORY_TRANSFORM
#define NXR_RENDER_HISTORY_TRANSFORM(matrix, position) ((matrix) * (position))
#endif

float4 NxrResolveIndirectHistory(NXR_RENDER_HISTORY_PARAMETERS int2 outputCell, int2 size,
    int2 extent, int stride, float4x4 clipToWorld, float4x4 previousProjection,
    float4 previousEyeWeight, float3 eye) {
    // The right half stores a world normal and signed receiver plane depth relative to the eye.
    // Pairing it with irradiance in one atlas keeps the pass to one color attachment.
    bool guide = outputCell.x >= size.x;
    int2 cell = outputCell - int2(guide ? size.x : 0, 0);
    float4 current = NXR_RENDER_HISTORY_CURRENT(cell, size);
    if (current.a <= 0.0 || (!guide && previousEyeWeight.w <= 0.0)) {
        return current;
    }

    int2 pixel = min(cell * stride + stride / 2, extent - 1);
    float depth = NXR_RENDER_HISTORY_DEPTH(pixel, extent);
    float3 shadingNormal = NXR_RENDER_HISTORY_NORMAL(pixel, extent);
    float magnitude = dot(shadingNormal, shadingNormal);
    if (depth >= 1.0 || magnitude <= 0.5) {
        return guide ? float4(0.0, 0.0, 0.0, 0.0) : current;
    }
    float3 normal = shadingNormal / sqrt(magnitude);
    float2 uv = (float2(pixel) + 0.5) / float2(extent);
    float2 ndc = uv * float2(2.0, -2.0) + float2(-1.0, 1.0);
    float4 world = NXR_RENDER_HISTORY_TRANSFORM(clipToWorld, float4(ndc, depth, 1.0));
    float3 position = world.xyz / world.w;
    if (guide) {
        float offset = dot(normal, position - eye);
        return abs(offset) < 65504.0 ? float4(normal, offset) : float4(0.0, 0.0, 0.0, 0.0);
    }

    float4 clip = NXR_RENDER_HISTORY_TRANSFORM(previousProjection, float4(position, 1.0));
    if (!(clip.w > 0.0 && clip.z >= 0.0 && clip.z <= clip.w)) {
        return current;
    }
    float2 previousUV = clip.xy / clip.w * float2(0.5, -0.5) + 0.5;
    float2 border = min(previousUV, 1.0 - previousUV);
    if (min(border.x, border.y) <= 0.0) {
        return current;
    }

    float2 coordinate = (previousUV * float2(extent) - (0.5 + float(stride / 2))) / float(stride);
    int2 first = int2(floor(coordinate));
    float2 fraction = fract(coordinate);
    float3 relative = position - previousEyeWeight.xyz;
    float tolerance = clamp(0.003 * length(relative), 0.006, 0.05);
    float4 history = float4(0.0, 0.0, 0.0, 0.0);
    // Each bilinear tap has its own guide, so a sky sample or another surface carries no weight.
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            int2 candidate = first + int2(x, y);
            int2 interior = clamp(candidate, int2(0, 0), size - 1);
            float2 delta = float2(candidate - interior);
            if (dot(delta, delta) > 0.0) {
                continue;
            }
            float4 priorGuide = NXR_RENDER_HISTORY_PREVIOUS(candidate + int2(size.x, 0), size);
            float alignment = smoothstep(0.9, 0.98, dot(normal, priorGuide.xyz));
            float difference = abs(dot(priorGuide.xyz, relative) - priorGuide.w);
            float coverage = alignment * (1.0 - smoothstep(tolerance, 2.0 * tolerance, difference));
            if (coverage <= 0.0) {
                continue;
            }
            float spatial = (x == 0 ? 1.0 - fraction.x : fraction.x) *
                            (y == 0 ? 1.0 - fraction.y : fraction.y);
            float4 prior = NXR_RENDER_HISTORY_PREVIOUS(candidate, size);
            history += float4(prior.rgb, 1.0) * (coverage * spatial * prior.a);
        }
    }
    if (history.a <= 1e-4) {
        return current;
    }

    // Limit old radiance to the local current estimate so moving lights cannot leave a bright trail.
    float3 low = current.rgb;
    float3 high = current.rgb;
    for (int tap = 0; tap < 4; ++tap) {
        int side = tap % 2 == 0 ? -1 : 1;
        int2 offset = tap < 2 ? int2(side, 0) : int2(0, side);
        float4 neighbor = NXR_RENDER_HISTORY_CURRENT(clamp(cell + offset, int2(0, 0), size - 1), size);
        if (neighbor.a > 0.0) {
            low = min(low, neighbor.rgb);
            high = max(high, neighbor.rgb);
        }
    }
    float3 prior = clamp(history.rgb / history.a, low, high);
    return float4(mix(current.rgb, prior, min(1.0, history.a) * previousEyeWeight.w), 1.0);
}
)glsl";

/**
 * @brief Adapt the GLSL trace inputs and native image origin to the temporal atlas.
 */
inline constexpr auto kVulkanIndirectHistoryInputs = R"glsl(
#ifdef NXR_RENDER_GI_TEMPORAL
#define int2 ivec2
#define float2 vec2
#define float3 vec3
#define float4 vec4
#define float4x4 mat4
#define NXR_RENDER_HISTORY_PARAMETERS
#define NXR_RENDER_HISTORY_CURRENT(p, size) texelFetch(inputImage, NativePixel(p, size), 0)
#define NXR_RENDER_HISTORY_PREVIOUS(p, size) texelFetch(previousImage, NativePixel(p, size), 0)
#define NXR_RENDER_HISTORY_DEPTH(p, extent) ReadDepth(p, extent)
#define NXR_RENDER_HISTORY_NORMAL(p, extent) ReadNormal(p, extent).xyz
#endif
)glsl";

/**
 * @brief Store the reprojected result and guide on opposite halves of the next atlas.
 */
inline constexpr auto kVulkanIndirectHistoryMain = R"glsl(
#ifdef NXR_RENDER_GI_TEMPORAL
void main() {
    ivec2 size = textureSize(inputImage, 0);
    outputColor = NxrResolveIndirectHistory(ViewCell(size), size, textureSize(depthImage, 0),
        int(resolve.w), clipToWorld, worldToClip, trace, resolve.xyz);
}
#endif
)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_POSTPROCESS_INDIRECT_HISTORY_SHADING_H
