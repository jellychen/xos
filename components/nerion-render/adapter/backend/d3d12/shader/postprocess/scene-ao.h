/**
 * @file scene-ao.h
 * @brief Gather, filter and apply opaque contact obscurance to the ambient light buffer.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_SCENE_AO_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_SCENE_AO_H

#include "horizon-occlusion-shading.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Append the scene AO kernels to the built-in fullscreen shader source.
 * @param source HLSL source declaring the fullscreen vertex output and primary image.
 */
inline void AppendSceneOcclusion(std::string& source) {
    source
        .append(R"hlsl(
Texture2D<float> aoDepth : register(t1);
Texture2D<float4> aoSurface : register(t10);
Texture2D<float4> aoAmbient : register(t11);

cbuffer SceneOcclusionControls : register(b1) {
    column_major float4x4 aoClipToWorld;
    float4 aoTrace;
    float4 aoResolve;
    float4 aoExtent;
};

#define NXR_RENDER_AO_FILTER_TEXTURES
#define NXR_RENDER_AO_VALUE(q) image.Load(int3(q, 0))
#define NXR_RENDER_AO_NORMAL(q) aoSurface.Load(int3(q, 0)).xyz
#define NXR_RENDER_AO_DEPTH_INPUT
#define NXR_RENDER_AO_READ_DEPTH(pixel) aoDepth.Load(int3(pixel, 0))
#define NXR_RENDER_AO_OUTSIDE(q, extent) (any(q < 0) || any(q >= extent))
#define NXR_RENDER_AO_SAME(q, pixel) all(q == pixel)
#define NXR_RENDER_AO_WORLD_TRANSFORM(matrix, point) mul(matrix, point)
#define NXR_RENDER_AO_COLUMN(matrix, index) float3(matrix[0][index], matrix[1][index], matrix[2][index])
#define NXR_RENDER_AO_LOOP [loop]
#define mix lerp
)hlsl")
        .append(kD3D12HorizonOcclusionShading)
        .append(kD3D12HorizonOcclusionFilter)
        .append(R"hlsl(
/*
 * Work in top-down integer pixels, matching the half-resolution guide centers
 * used by Metal. Odd extents clamp their last sample to the last source pixel.
 */
int2 SceneAoGuide(int2 cell, int2 extent, int stride) {
    return min(cell * stride + stride / 2, extent - 1);
}

float SceneAoEyeDepth(float depth) {
    return aoResolve.w > 0.0 ? lerp(aoTrace.x, aoTrace.y, depth)
        : aoTrace.x * aoTrace.y / (aoTrace.y - depth * (aoTrace.y - aoTrace.x));
}

float3 SceneAoUnit(float3 direction) {
    return direction * rsqrt(max(dot(direction, direction), 1e-8));
}

float SceneAoMax(float3 value) {
    return max(max(value.x, value.y), value.z);
}

float4 SceneAoGatherFragment(Varying input) : SV_Target {
    const int2 extent = int2(aoExtent.xy);
    const int2 cell = int2(input.position.xy);
    const int2 pixel = SceneAoGuide(cell, extent, int(aoResolve.z));
    const float d = NXR_RENDER_AO_READ_DEPTH(pixel);
    if (d >= 1.0 || SceneAoMax(aoAmbient.Load(int3(pixel, 0)).rgb) <= 0.001) {
        return (float4)0.0;
    }

    const float3 center = NxrAoWorld(pixel, d, extent, aoClipToWorld);
    const float3 normal = SceneAoUnit(NXR_RENDER_AO_NORMAL(pixel));
    const float z = aoResolve.w > 0.0 ? 1.0 : SceneAoEyeDepth(d);
    const float radius = aoTrace.z;
    const float radiusPixels = min(abs(aoResolve.y) * radius / z, float(max(extent.x, extent.y)));
    if (aoResolve.y < 0.0) {
        const float amount = NxrHorizonObscurance(
            pixel, cell, extent, center, normal, aoClipToWorld, radius, radiusPixels, aoTrace.w);
        return float4(amount, 0.0, 0.0, 1.0);
    }

    /*
     * Interleave four rotations of the same golden-angle spiral so each
     * interior bilateral footprint contains a representative set of taps.
     */
    static const float2 rotations[4] = {
        float2(1, 0), float2(0, 1), float2(0, -1), float2(-1, 0)
    };
    static const float2 offsets[10] = {
        float2(0.1000000, 0.0000000), float2(-0.1474738, -0.1350981),
        float2(0.0262277, 0.2988513), float2(0.2433756, -0.3174403),
        float2(-0.4923567, 0.0870910), float2(0.5062532, 0.3220369),
        float2(-0.1817230, -0.6760006), float2(-0.3687257, 0.7099587),
        float2(0.8453892, -0.3087347), float2(-0.9243455, -0.3815565)
    };
    const float2 rotation = rotations[(cell.x & 1) | ((cell.y & 1) << 1)];
    const float inverseRadiusSquared = 1.0 / (radius * radius);
    float obscurance = 0.0;
    [loop]
    for (int i = 0; i < 10; ++i) {
        const float2 offset = offsets[i];
        const float2 delta = offset * rotation.x + float2(-offset.y, offset.x) * rotation.y;
        const int2 q = pixel + int2(round(radiusPixels * delta));
        if (NXR_RENDER_AO_OUTSIDE(q, extent) || NXR_RENDER_AO_SAME(q, pixel)) {
            continue;
        }
        const float other = NXR_RENDER_AO_READ_DEPTH(q);
        if (other >= 1.0) {
            continue;
        }
        const float3 direction = NxrAoWorld(q, other, extent, aoClipToWorld) - center;
        const float distanceSq = dot(direction, direction);
        const float height = max(0.0, dot(direction, normal) - aoTrace.w);
        const float attenuation = max(0.0, 1.0 - distanceSq * inverseRadiusSquared);
        obscurance += height * rsqrt(max(distanceSq, 1e-5)) * attenuation * attenuation;
    }
    return float4(obscurance * 0.3, 0.0, 0.0, 1.0);
}

float4 SceneAoFilterFragment(Varying input) : SV_Target {
    const int2 cell = int2(input.position.xy);
    const int2 extent = int2(aoExtent.xy);
    const int stride = int(aoResolve.z);
    const int2 pixel = SceneAoGuide(cell, extent, stride);
    const float centerDepth = SceneAoEyeDepth(NXR_RENDER_AO_READ_DEPTH(pixel));
    if (aoResolve.y < 0.0) {
        const float z = aoResolve.w > 0.0 ? 1.0 : centerDepth;
        return NxrAoFilter(cell, extent, stride, aoTrace.z, -aoResolve.y * aoTrace.z / z,
                           aoClipToWorld);
    }

    const float4 base = NXR_RENDER_AO_VALUE(cell);
    if (base.a == 0.0) {
        return base;
    }
    const int2 grid = int2(aoExtent.zw);
    const float3 normal = SceneAoUnit(NXR_RENDER_AO_NORMAL(pixel));
    float sum = 4.0 * base.r;
    float total = 4.0;
    /*
     * The kernel spans both spatial axes at gather resolution. Zero weight at
     * depth and normal discontinuities avoids halos around thin occluders.
     */
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            const int2 q = cell + int2(x, y);
            if ((x == 0 && y == 0) || NXR_RENDER_AO_OUTSIDE(q, grid)) {
                continue;
            }
            const float4 value = NXR_RENDER_AO_VALUE(q);
            if (value.a == 0.0) {
                continue;
            }
            const int2 guide = SceneAoGuide(q, extent, stride);
            const float guideDepth = SceneAoEyeDepth(NXR_RENDER_AO_READ_DEPTH(guide));
            const float depthWeight = 1.0 - smoothstep(0.0, 0.025 + 0.025 * centerDepth,
                                                       abs(guideDepth - centerDepth));
            const float orientation = smoothstep(0.75, 0.98, dot(normal, NXR_RENDER_AO_NORMAL(guide)));
            const float weight = (x == 0 || y == 0 ? 2.0 : 1.0) * depthWeight * orientation;
            sum += weight * value.r;
            total += weight;
        }
    }
    return float4(sum / total, 0.0, 0.0, 1.0);
}

float4 SceneAoResolveFragment(Varying input) : SV_Target {
    const int2 pixel = int2(input.position.xy);
    const float3 ambient = aoAmbient.Load(int3(pixel, 0)).rgb;
    if (SceneAoMax(ambient) <= 0.001) {
        return (float4)0.0;
    }

    const int2 extent = int2(aoExtent.xy);
    const int2 last = int2(aoExtent.zw) - 1;
    const int stride = int(aoResolve.z);
    const float2 coordinate = (float2(pixel) - float(stride / 2)) / float(stride);
    const int2 first = int2(floor(coordinate));
    const float2 fraction = frac(coordinate);
    const float centerDepth = SceneAoEyeDepth(NXR_RENDER_AO_READ_DEPTH(pixel));
    const float3 normal = SceneAoUnit(NXR_RENDER_AO_NORMAL(pixel));
    float sum = 0.0;
    float total = 0.0;
    for (int y = 0; y < 2; ++y) {
        for (int x = 0; x < 2; ++x) {
            const float2 spatial = float2(x ? fraction.x : 1.0 - fraction.x,
                                          y ? fraction.y : 1.0 - fraction.y);
            if (spatial.x == 0.0 || spatial.y == 0.0) {
                continue;
            }
            const int2 q = clamp(first + int2(x, y), int2(0, 0), last);
            const float4 value = NXR_RENDER_AO_VALUE(q);
            if (value.a == 0.0) {
                continue;
            }
            const int2 guide = SceneAoGuide(q, extent, stride);
            const float guideDepth = SceneAoEyeDepth(NXR_RENDER_AO_READ_DEPTH(guide));
            const float depthWeight = 1.0 - smoothstep(0.0, 0.045 + 0.03 * centerDepth,
                                                       abs(guideDepth - centerDepth));
            const float weight = spatial.x * spatial.y * depthWeight *
                smoothstep(0.8, 1.0, dot(normal, SceneAoUnit(NXR_RENDER_AO_NORMAL(guide))));
            sum += weight * value.r;
            total += weight;
        }
    }

    /*
     * The output merger subtracts just this RGB energy. It preserves destination
     * alpha, any direct lighting and any emission already rasterized into color.
     */
    return float4(ambient * saturate(aoResolve.x * sum / max(total, 0.05)), 0.0);
}
)hlsl");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
