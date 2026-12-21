/**
 * @file custom.h
 * @brief Default D3D12 vertex stage for authored fullscreen effects.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_CUSTOM_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_CUSTOM_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Generate a viewport-covering triangle with top-down TEXCOORD0.
 */
inline constexpr char kDefaultShaderVertex[] = R"hlsl(
struct Raster {
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

Raster NxrShaderVertex(uint id : SV_VertexID) {
    Raster output;
    output.uv = float2((id << 1) & 2, id & 2);
    output.position = float4(output.uv * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
    return output;
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
