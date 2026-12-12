/**
 * @file substrate.h
 * @brief Connect the D3D12 material image to the shared scattering and filtering functions.
 */

#ifndef NXR_ADAPTER_D3D12_SHADER_SUBSTRATE_H
#define NXR_ADAPTER_D3D12_SHADER_SUBSTRATE_H

#include "../../../pbr-shading.h"

#include <string>

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Supply HLSL texture operations and scalar splats for the shared material shader.
 * @details Both paths select a mip using the same source-space footprint. A native
 * texture still uses hardware interpolation at that level.
 * @param source Forward shader source with the native raster and View lighting preamble.
 */
inline void AppendSubstrate(std::string& source) {
    source.append(R"hlsl(
#define NXR_SUBSTRATE 1
#define NXR_DATA_PARAMETERS
#define NXR_DATA_ARGUMENTS
#define NXR_DATA_NATIVE(uv) substrateMap.Sample(substrateSampler,uv)
#define NXR_DATA_NATIVE_LOD(uv,lod) substrateMap.SampleLevel(substrateSampler,uv,lod)
#define NXR_DATA_READ(pixel) substrateMap.Load(int3(pixel,0))
#define NXR_DX ddx_fine
#define NXR_DY ddy_fine
#define NXR_DATA_I2(value) ((int2)(value))
#define NXR_PBR_F3(value) ((float3)(value))
#define mix lerp

Texture2D substrateMap : register(t24);
SamplerState substrateSampler : register(s6);

static const float nxrInvPi = 0.3183098861837907;
)hlsl");
    source.append(kMaterialDataSampling);
    source.append(kPbrShadingFunctions);
    source.append(
        "\n#undef mix\n#undef NXR_DX\n#undef NXR_DY\n#undef NXR_DATA_I2\n#undef NXR_PBR_F3\n"
        "#undef NXR_DATA_NATIVE_LOD\n");
}

}  // namespace XOS::Nerion::Detail::D3D
#endif
