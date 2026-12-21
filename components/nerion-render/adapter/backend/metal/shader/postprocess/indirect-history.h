/**
 * @file indirect-history.h
 * @brief Metal resource bindings for the shared diffuse temporal resolve.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_INDIRECT_HISTORY_SHADER_H
#define NXR_RENDER_ADAPTER_METAL_INDIRECT_HISTORY_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Bind the native sample types to the portable temporal kernel.
 */
inline constexpr auto metalIndirectHistoryInputs = R"msl(
#define NXR_RENDER_HISTORY_PARAMETERS texture2d<float> currentImage, texture2d<float> previousImage, \
    depth2d<float> currentDepth, texture2d<float> currentNormal,
#define NXR_RENDER_HISTORY_CURRENT(p, size) currentImage.read(uint2(p))
#define NXR_RENDER_HISTORY_PREVIOUS(p, size) previousImage.read(uint2(p))
#define NXR_RENDER_HISTORY_DEPTH(p, extent) currentDepth.read(uint2(p))
#define NXR_RENDER_HISTORY_NORMAL(p, extent) currentNormal.read(uint2(p)).xyz
)msl";

/**
 * @brief Record the updated direct-color-independent irradiance and its receiver guides.
 */
inline constexpr auto metalIndirectHistoryMain = R"msl(
#undef NXR_RENDER_HISTORY_PARAMETERS
#undef NXR_RENDER_HISTORY_CURRENT
#undef NXR_RENDER_HISTORY_PREVIOUS
#undef NXR_RENDER_HISTORY_DEPTH
#undef NXR_RENDER_HISTORY_NORMAL

struct IndirectHistoryData {
    float4x4 previousProjection;
    float4x4 clipToWorld;
    float4 previousEyeWeight;
    float4 eyeStride;
};

fragment float4 IndirectHistoryFragment(Varying in [[stage_in]],
    constant IndirectHistoryData& view [[buffer(0)]],
    texture2d<float> bounce [[texture(0)]], depth2d<float> depth [[texture(1)]],
    texture2d<float> surface [[texture(2)]], texture2d<float> history [[texture(3)]]) {
    int2 size = int2(bounce.get_width(), bounce.get_height());
    int2 extent = int2(depth.get_width(), depth.get_height());
    return NxrResolveIndirectHistory(bounce, history, depth, surface, int2(in.position.xy),
        size, extent, int(view.eyeStride.w), view.clipToWorld, view.previousProjection,
        view.previousEyeWeight, view.eyeStride.xyz);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
