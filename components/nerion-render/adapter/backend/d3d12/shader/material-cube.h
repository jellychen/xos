/**
 * @file material-cube.h
 * @brief Sample an authored cube atlas with the shared material ray and face rules.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_MATERIAL_CUBE_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_MATERIAL_CUBE_H

#include "basic-cube-shading.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Define the ray routines before compiling the native vertex and pixel entries.
 * @param source Shader body using the material cube row layout.
 */
inline void PrependMaterialCube(std::string& source) {
    const auto layout = R"hlsl(
struct MaterialCubeRows {
    float4 controls;
    float4 axisX;
    float4 axisY;
    float4 axisZ;
};

#define mix lerp
)hlsl";
    source.insert(0, std::string{layout} + kD3D12BasicCubeShading + "\n#undef mix\n");
}

/**
 * @brief Address level zero with the authored cube sampler and its one-texel face gutters.
 */
inline constexpr char kMaterialCubeSampling[] = R"hlsl(
SamplerState materialCubeSampler : register(s14);

float3 SampleMaterialCube(float3 direction, bool captured) {
    float3 location = CubeFace(direction, float2(1.0, 0.0));
    if (captured) {
        location.x = 1.0 - location.x;
    }
    uint width, height;
    environmentAtlas.GetDimensions(width, height);
    const float row = floor(location.z / 3.0);
    const float2 tile = float2(location.z - 3.0 * row, row);
    const float stride = float(width) / 3.0;
    const float2 uv = (tile * stride + 1.0 + location.xy * (stride - 2.0)) /
                      float2(width, height);
    return environmentAtlas.SampleLevel(materialCubeSampler, uv, 0.0).rgb;
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
