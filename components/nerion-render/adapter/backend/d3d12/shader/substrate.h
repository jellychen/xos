/**
 * @file substrate.h
 * @brief Connect the D3D12 material image to the scattering and filtering functions.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_SUBSTRATE_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_SUBSTRATE_H

#include "pbr-shading.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Supply HLSL texture operations and scalar splats for the material shader.
 * @details Native textures use the bound hardware sampler for level selection and
 * interpolation. Packed regions require their own source-space footprint.
 * @param source Forward shader source with the native raster and View lighting preamble.
 */
inline void AppendSubstrate(std::string& source) {
    source.append(R"hlsl(
#define NXR_RENDER_SUBSTRATE 1
#define NXR_RENDER_DATA_PARAMETERS
#define NXR_RENDER_DATA_ARGUMENTS
#define NXR_RENDER_DATA_DIRECT_SAMPLE
#define NXR_RENDER_DATA_NATIVE(uv) substrateMap.Sample(substrateSampler,uv)
#define NXR_RENDER_DATA_NATIVE_LOD(uv,lod) substrateMap.SampleLevel(substrateSampler,uv,lod)
#define NXR_RENDER_DATA_READ(pixel) substrateMap.Load(int3(pixel,0))
#define NXR_RENDER_DX ddx_fine
#define NXR_RENDER_DY ddy_fine
#define NXR_RENDER_DATA_I2(value) ((int2)(value))
#define NXR_RENDER_PBR_F3(value) ((float3)(value))
#define mix lerp

Texture2D substrateMap : register(t24);
Texture2D pairedSubstrateMap : register(t27);
SamplerState substrateSampler : register(s6);

static const float nxrInvPi = 0.3183098861837907;
)hlsl");
    source.append(kD3D12MaterialDataSampling);
    source.append(kD3D12PbrShadingFunctions);
    source.append(
        "\n#undef mix\n#undef NXR_RENDER_DX\n#undef NXR_RENDER_DY\n#undef "
        "NXR_RENDER_DATA_I2\n#undef NXR_RENDER_PBR_F3\n"
        "#undef NXR_RENDER_DATA_DIRECT_SAMPLE\n#undef NXR_RENDER_DATA_NATIVE_LOD\n");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
