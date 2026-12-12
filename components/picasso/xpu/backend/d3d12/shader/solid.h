/**
 * @file solid.h
 * @brief Shader Model 5 strip expansion for the D3D12 graphics pipeline.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_D3D12_SHADER_SOLID_H
#define XOS_PICASSO_XPU_BACKEND_D3D12_SHADER_SOLID_H

namespace XOS::Picasso::Xpu::Detail {

/**
 * @brief Expand instanced vertices and interpolate the premultiplied coverage ramp.
 */
inline constexpr char kD3D12Solid[] = R"hlsl(
struct Varying {
    float4 position : SV_Position;
    float4 color : COLOR;
};

Varying Expand(float4 x : XCOORD, float4 y : YCOORD, uint2 words : DATA,
               uint corner : SV_VertexID) {
    Varying output;
    output.position = float4(x[corner], y[corner], 0, 1);
    uint4 channels = (words.xxxx >> uint4(16, 8, 0, 24)) & 255u;
    float coverage = (words.y >> (corner * 8u)) & 255u;
    output.color = float4(channels) * (coverage / 65025.0);
    return output;
}

float4 Shade(Varying input) : SV_Target {
    return input.color;
}
)hlsl";

}

#endif
