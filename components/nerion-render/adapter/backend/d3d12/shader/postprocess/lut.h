/**
 * @file lut.h
 * @brief D3D12 trilinear grading on an immutable native 3D texture.
 */

#ifndef NXR_RENDER_ADAPTER_D3D12_SHADER_LUT_H
#define NXR_RENDER_ADAPTER_D3D12_SHADER_LUT_H

namespace XOS::Nerion::Detail::D3D {

/**
 * @brief Match the Metal voxel centers and grade straight RGB before restoring coverage.
 */
inline constexpr char kLutShader[] = R"hlsl(
Texture3D<float4> lookup : register(t1);

float4 LutFragment(Varying input) : SV_Target {
    const float4 source = image.SampleLevel(linearClamp,input.uv,0);
    if (source.a <= 0.0) {
        return source;
    }
    const float3 color = source.rgb/source.a;
    const float3 lattice = saturate((color-tint.xyz)*coverage.xyz);
    const float pitch = 1.0/coverage.w;
    const float3 uvw = lattice*(1.0-pitch)+0.5*pitch;
    const float3 graded = lookup.SampleLevel(linearClamp,uvw,0).rgb;
    return float4(lerp(color,graded,tint.w)*source.a,source.a);
}
)hlsl";

}  // namespace XOS::Nerion::Detail::D3D
#endif
