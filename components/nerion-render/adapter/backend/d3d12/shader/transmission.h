/**
 * @file transmission.h
 * @brief Bind the resolved D3D12 scene color to the shared glass integrator.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_TRANSMISSION_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_TRANSMISSION_H

#include "transmission-shading.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Supply HLSL texture, projection and derivative operations to the portable shader.
 * @param source Shader source containing the common lighting buffer and raster samplers.
 */
inline void AppendTransmission(std::string& source) {
    source.append(R"hlsl(
#define NXR_RENDER_TRANSMISSION 1
#define NXR_RENDER_BACKDROP_COMBINE_DIVISIONS
#define NXR_RENDER_BACKDROP_PARAMETERS
#define NXR_RENDER_BACKDROP_ARGUMENTS
#define NXR_RENDER_BACKDROP_SIZE(lod) BackdropSize(lod)
#define NXR_RENDER_BACKDROP_SAMPLE(uv,lod) backdropMap.SampleLevel(linearClamp,float2((uv).x,1.0-(uv).y),lod)
#define NXR_RENDER_VOLUME_PROJECT(matrix, point) mul(matrix, point)
#define NXR_RENDER_VOLUME_VIEW(field) field
#define NXR_RENDER_VOLUME_F2(value) ((float2)(value))
#define NXR_RENDER_VOLUME_F3(value) ((float3)(value))
#define NXR_RENDER_VOLUME_F4(value) ((float4)(value))
#define NXR_RENDER_DX ddx
#define NXR_RENDER_DY ddy
#define NxrUnit TransmissionUnit
#define mix lerp

Texture2D backdropMap : register(t20);

float2 BackdropSize(float mip) {
    /*
     * The capture's exact size is already available in the View constants. Derive each
     * floor-halved level without querying the texture again for each cubic tap sequence.
     */
    return max(floor(imageExtents.zw * exp2(-mip)),1.0);
}

float3 TransmissionUnit(float3 value) {
    return value*rsqrt(max(dot(value,value),1e-20));
}
)hlsl");
    source.append(kD3D12TransmissionShadingFunctions);
    source.append("\n#undef mix\n#undef NxrUnit\n#undef NXR_RENDER_DX\n#undef NXR_RENDER_DY\n");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
