/**
 * @file unreal-bloom-composite.h
 * @brief Native shader for the half-resolution Unreal Bloom resolve.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_UNREAL_BLOOM_COMPOSITE_H
#define NXR_RENDER_ADAPTER_METAL_UNREAL_BLOOM_COMPOSITE_H

namespace XOS::Nerion::Detail {

/**
 * @brief Combine five already blurred images and derive additive coverage.
 */
inline constexpr auto metalUnrealBloomComposite = R"msl(
fragment float4 UnrealBloomCompositeFragment(
    Varying in [[stage_in]],
    constant float4* gains [[buffer(0)]],
    texture2d<float> level0 [[texture(0)]],
    texture2d<float> level1 [[texture(1)]],
    texture2d<float> level2 [[texture(2)]],
    texture2d<float> level3 [[texture(3)]],
    texture2d<float> level4 [[texture(4)]]) {
    constexpr sampler linear(address::clamp_to_edge, filter::linear);
    float3 halo =
        level0.sample(linear, in.uv).rgb * gains[0].rgb +
        level1.sample(linear, in.uv).rgb * gains[1].rgb +
        level2.sample(linear, in.uv).rgb * gains[2].rgb +
        level3.sample(linear, in.uv).rgb * gains[3].rgb +
        level4.sample(linear, in.uv).rgb * gains[4].rgb;
    return float4(halo, max(halo.r, max(halo.g, halo.b)));
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
