/**
 * @file rect-area.h
 * @brief Bind the shared LTC fit and polygon integral to the native HLSL forward shaders.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_RECT_AREA_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_RECT_AREA_H

#include "environment-shadow-shading.h"
#include "rect-area-shading.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Append rectangle evaluation after the light View and surface declarations.
 * @param source Forward fragment source that will call the shared integral.
 */
inline void AppendRectArea(std::string& source) {
    source
        .append(R"hlsl(
#define NXR_RENDER_RECT_AREA 1
#ifndef NXR_RENDER_MAX_LIGHTS
#define NXR_RENDER_MAX_LIGHTS 64
#endif
#define NXR_RENDER_AREA_PARAMETERS
#define NXR_RENDER_AREA_ARGUMENTS
#define NXR_RENDER_AREA_VIEW
#define NXR_RENDER_AREA_VIEW_MEMBER(member) member
#define NXR_RENDER_AREA_ACCUMULATOR inout float3
#define NXR_RENDER_AREA_MATRIX(x,y,z) transpose(float3x3(x,y,z))
#define NXR_RENDER_AREA_TRANSFORM(matrix,vector) mul(matrix,vector)
#define NxrUnit Unit
#define mix lerp

Texture2D<float4> areaFit : register(t26);

float4 NxrAreaMatrix(int index) {
    // Each texel stores the four nonzero terms of one fitted matrix.
    return areaFit.Load(int3(index & 63, index >> 6, 0));
}

float2 NxrAreaFresnel(int index) {
    // Two Fresnel pairs share one texel below the matrix rows.
    const int pairIndex = index >> 1;
    const float4 pairs = areaFit.Load(int3(pairIndex & 63, 64 + (pairIndex >> 6), 0));
    return (index & 1) != 0 ? pairs.zw : pairs.xy;
}
)hlsl")
        .append(kD3D12RectAreaShading)
        .append(kD3D12RectAreaContribution)
        .append(kD3D12EnvironmentShadowShading)
        .append(R"hlsl(
#undef mix
#undef NxrUnit
#undef NXR_RENDER_AREA_PARAMETERS
#undef NXR_RENDER_AREA_ARGUMENTS
#undef NXR_RENDER_AREA_VIEW
#undef NXR_RENDER_AREA_VIEW_MEMBER
#undef NXR_RENDER_AREA_ACCUMULATOR
#undef NXR_RENDER_AREA_MATRIX
#undef NXR_RENDER_AREA_TRANSFORM
)hlsl");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
