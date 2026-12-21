/**
 * @file environment-radiance-kernel.h
 * @brief Vulkan environment radiance kernel.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ENVIRONMENT_RADIANCE_KERNEL_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ENVIRONMENT_RADIANCE_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Sample the same environment when shading and replacing a reflected hit.
 */
inline constexpr auto kVulkanEnvironmentRadiance = R"glsl(
const float nxrEnvironmentMaxLevel = 5.0;

float3 NxrEnvironmentRay(float3 ray, float4 rotation) {
    /*
     * A level horizon stores cos(-yaw), sin(-yaw), 0, 0. For a tilted
     * panorama the same lanes hold the inverse quaternion in W Y X Z order.
     * Both paths are uniform across the draw, including the SSR fallback.
     */
    if (rotation.z == 0.0 && rotation.w == 0.0) {
        return float3(rotation.x * ray.x + rotation.y * ray.z, ray.y,
                      rotation.x * ray.z - rotation.y * ray.x);
    }
    float3 v = rotation.zyw;
    return ray + 2.0 * cross(v, cross(v, ray) + rotation.x * ray);
}

float3 NxrEnvironmentFace(float3 ray) {
    float3 axes = abs(ray);
    if (axes.x >= axes.y && axes.x >= axes.z) {
        bool positive = ray.x >= 0.0;
        float2 uv = float2(positive ? -ray.z : ray.z, -ray.y) * (0.5 / axes.x) + 0.5;
        return float3(uv, positive ? 0.0 : 1.0);
    }
    if (axes.y >= axes.z) {
        bool positive = ray.y >= 0.0;
        float2 uv = float2(ray.x, positive ? ray.z : -ray.z) * (0.5 / axes.y) + 0.5;
        return float3(uv, positive ? 2.0 : 3.0);
    }
    bool positive = ray.z >= 0.0;
    float2 uv = float2(positive ? ray.x : -ray.x, -ray.y) * (0.5 / axes.z) + 0.5;
    return float3(uv, positive ? 4.0 : 5.0);
}

// Uploaded cubes and rendered cubes both include a one-texel cross-face gutter.
float3 NxrMaterialCube(sampler2D map, float3 ray, bool captured, bool bottomUp) {
    float3 location = NxrEnvironmentFace(ray);
    if (captured) {
        location.x = 1.0 - location.x;
    }
    float2 extent = float2(textureSize(map, 0));
    float row = floor(location.z / 3.0);
    float2 tile = float2(location.z - 3.0 * row, row);
    float stride = extent.x / 3.0;
    float2 uv = (tile * stride + 1.0 + location.xy * (stride - 2.0)) / extent;
    if (bottomUp) {
        uv.y = 1.0 - uv.y;
    }
    return textureLod(map, uv, 0.0).rgb;
}

// Resolve texture metadata once and pass it to every tap of the lighting lobe.
struct NxrRadianceLayout {
    float2 extent;
    float base;
    float lastBand;
    bool linear;
};

NxrRadianceLayout NxrRadianceAtlas(sampler2D map, bool linear) {
    float2 extent = float2(textureSize(map, 0));
    float base = float(int(extent.x) / 3 - 2);
    return NxrRadianceLayout(extent, base, base == 512.0 ? 6.0 : nxrEnvironmentMaxLevel, linear);
}

float4 NxrEnvironmentAddress(float3 ray, float4 rotation) {
    float3 location = NxrEnvironmentFace(NxrEnvironmentRay(ray, rotation));
    float row = floor(location.z / 3.0);
    float2 tile = float2(location.z - 3.0 * row, row);
    // Share the in-face coordinates and gutter offset between the two roughness taps.
    return float4(tile + clamp(location.xy, 0.0, 1.0), 2.0 * tile + 1.0);
}

float2 NxrEnvironmentUV(float4 address, float band, float nominal, NxrRadianceLayout atlas) {
    // A constant environment has no bands. A 128-texel capture can repeat its minimum face
    // size at the last level, but its row starts after the preceding geometric sequence.
    if (atlas.base < 0.0) {
        return float2(0.5);
    }
    float lower = 2.0 * (atlas.base + 2.0);
    float halfBase = atlas.base * 0.5;
    float2 origin = band < 2.0 ? float2(0.0, lower * band)
        : float2(3.0 * (halfBase + 2.0), lower + 2.0 * (halfBase - 2.0 * nominal + 2.0 * (band - 2.0)));
    return (origin + max(8.0, nominal) * address.xy + address.zw) / atlas.extent;
}

float3 NxrEnvironmentSample(sampler2D map, float4 address,
                            float band, float nominal, NxrRadianceLayout atlas) {
    // Explicit level zero avoids implicit derivatives across faces and packed bands.
    float2 uv = NxrEnvironmentUV(address, band, nominal, atlas);
    float4 color = textureLod(map, uv, 0.0);
    return atlas.linear ? color.rgb : color.rgb * color.a * 16.0;
}

float3 NxrEnvironmentIrradiance(sampler2D map, float3 normal, float4 environment, float4 rotation) {
    NxrRadianceLayout atlas = NxrRadianceAtlas(map, environment.w < 0.0);
    float4 address = NxrEnvironmentAddress(normal, rotation);
    return NxrEnvironmentSample(map, address, atlas.lastBand,
                                atlas.base * exp2(-atlas.lastBand), atlas);
}

float3 NxrEnvironmentBands(sampler2D map, float3 ray, float bandPosition,
                              float4 rotation, NxrRadianceLayout atlas) {
    float band = floor(bandPosition);
    float nominal = atlas.base * exp2(-band);
    float4 address = NxrEnvironmentAddress(ray, rotation);
    float3 sharp = NxrEnvironmentSample(map, address, band, nominal, atlas);
    // At an exact level or on a one-texel environment there is no second contributing tap.
    if (band >= atlas.lastBand || band == bandPosition || atlas.base < 0.0) {
        return sharp;
    }
    float3 soft = NxrEnvironmentSample(map, address, band + 1.0, nominal * 0.5, atlas);
    return mix(sharp, soft, bandPosition - band);
}

float3 NxrEnvironmentRadiance(sampler2D map, float3 ray, float roughness,
                              float4 rotation, NxrRadianceLayout atlas) {
    float bandPosition = roughness * (2.0 - roughness) * atlas.lastBand;
    return NxrEnvironmentBands(map, ray, bandPosition, rotation, atlas);
}

float3 NxrEnvironmentRadiance(sampler2D map, float3 ray, float roughness, float4 environment, float4 rotation) {
    return NxrEnvironmentRadiance(map, ray, roughness, rotation,
                                  NxrRadianceAtlas(map, environment.w < 0.0));
}

)glsl";

}  // namespace XOS::Nerion::Detail

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_ENVIRONMENT_RADIANCE_KERNEL_H
