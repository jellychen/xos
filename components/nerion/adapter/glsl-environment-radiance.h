/**
 * @file glsl-environment-radiance.h
 * @brief Shared RGBM environment atlas addressing and filtering for the GLSL backends.
 */

#ifndef NXR_ADAPTER_GLSL_ENVIRONMENT_RADIANCE_H
#define NXR_ADAPTER_GLSL_ENVIRONMENT_RADIANCE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Sample the same environment when shading and replacing a reflected hit.
 */
inline constexpr auto glslEnvironmentRadiance = R"glsl(
const float nxrEnvironmentMaxLevel = 5.0;

float3 NxrEnvironmentFace(float3 ray, float2 rotation) {
    // Rotate in world space and choose the major cube face before sampling any roughness level.
    ray = float3(rotation.x * ray.x + rotation.y * ray.z, ray.y,
                 rotation.x * ray.z - rotation.y * ray.x);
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
    float3 location = NxrEnvironmentFace(ray, float2(1.0, 0.0));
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

float2 NxrEnvironmentUV(float3 location, float level) {
    // The atlas stores three padded faces across each row. Lower levels share the lower band.
    float size = exp2(8.0 - level);
    float row = floor(location.z / 3.0);
    float2 face = float2(location.z - 3.0 * row, row);
    float2 origin = level < 2.0 ? float2(0.0, 516.0 * level)
        : float2(390.0, 516.0 + 2.0 * (128.0 - 2.0 * size + 2.0 * (level - 2.0)));
    return (origin + face * (size + 2.0) + 1.0 + clamp(location.xy, 0.0, 1.0) * size) /
        float2(774.0, 776.0);
}

float3 NxrDecodeHDR(float4 rgbm) {
    return rgbm.rgb * rgbm.a * 16.0;
}

// Live atlases store linear radiance in consecutive bands, with a gutter on every face.
float2 NxrLinearEnvironmentUV(float3 location, int level, float2 extent) {
    int base = int(extent.x) / 3 - 2;
    int top = 0;
    for (int i = 0; i < level; ++i) {
        top += 2 * (max(base >> i, 8) + 2);
    }
    float size = float(max(base >> level, 8));
    float row = floor(location.z / 3.0);
    float2 tile = float2(location.z - 3.0 * row, row);
    return (float2(0.0, float(top)) + tile * (size + 2.0) +
        1.0 + clamp(location.xy, 0.0, 1.0) * size) / extent;
}

// Each packed cube level lives in the base texture. Explicit sampling avoids implicit
// derivatives across atlas tiles when neighboring fragments reflect different cube faces.
float3 NxrEnvironmentSample(sampler2D environmentMap,
                            float3 location, float mip, bool linearAtlas) {
    if (linearAtlas) {
        return textureLod(environmentMap, NxrLinearEnvironmentUV(
            location, int(mip), float2(textureSize(environmentMap, 0))), 0.0).rgb;
    }
    float2 uv = NxrEnvironmentUV(location, mip);
    return NxrDecodeHDR(textureLod(environmentMap, uv, 0.0));
}

// Filter spatially within both cube levels before blending their decoded linear radiance.
float3 NxrEnvironmentRadiance(sampler2D environmentMap,
                              float3 ray, float roughness, float4 environment) {
    float level = roughness * (2.0 - roughness) * nxrEnvironmentMaxLevel;
    float band = floor(level);
    float3 location = NxrEnvironmentFace(ray, environment.yz);
    bool linearAtlas = environment.w < 0.0;
    float3 sharp = NxrEnvironmentSample(environmentMap, location, band, linearAtlas);
    float3 soft = NxrEnvironmentSample(
        environmentMap, location, min(band + 1.0, nxrEnvironmentMaxLevel), linearAtlas);
    return mix(sharp, soft, level - band);
}

)glsl";

}  // namespace XOS::Nerion::Detail
#endif
