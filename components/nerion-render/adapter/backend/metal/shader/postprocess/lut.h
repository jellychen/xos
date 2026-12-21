/**
 * @file lut.h
 * @brief Native three-dimensional color lookup for a fullscreen grade.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_LUT_SHADER_H
#define NXR_RENDER_ADAPTER_METAL_LUT_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Sample color at the LUT's voxel centers and restore premultiplied coverage.
 */
inline constexpr auto metalLutFragment = R"msl(
fragment float4 LutFragment(Varying in [[stage_in]], constant float4* controls [[buffer(0)]],
                            texture2d<float> image [[texture(0)]],
                            texture3d<float> lookup [[texture(1)]]) {
    constexpr sampler linear(address::clamp_to_edge, filter::linear);
    float4 inputColor = image.sample(linear, in.uv);
    const float4 minimumIntensity = controls[0];
    const float4 domainSize = controls[1];
    if (inputColor.a <= 0.0) {
        return inputColor;
    }
    float3 color = inputColor.rgb / inputColor.a;
    float3 lattice = clamp((color - minimumIntensity.xyz) * domainSize.xyz,
                          float3(0.0), float3(1.0));
    // Map endpoints to the centers of the first and last voxels rather than texture borders.
    float pitch = 1.0 / domainSize.w;
    float3 uvw = lattice * (1.0 - pitch) + 0.5 * pitch;
    float3 graded = lookup.sample(linear, uvw).rgb;
    return float4(mix(color, graded, minimumIntensity.w) * inputColor.a, inputColor.a);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
