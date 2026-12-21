/**
 * @file depth-preview.h
 * @brief METAL visualization of sampleable scene depth.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_DEPTH_PREVIEW_H
#define NXR_RENDER_ADAPTER_METAL_DEPTH_PREVIEW_H

namespace XOS::Nerion::Detail {

/**
 * @brief Normalize opaque scene depth for inspecting the depth surface.
 */
inline constexpr auto metalDepthPreview = R"msl(
fragment float4 DepthPreviewFragment(Varying in [[stage_in]], constant float2& clipPlanes [[buffer(0)]],
                                     depth2d<float> image [[texture(0)]]) {
    constexpr sampler nearest(address::clamp_to_edge, filter::nearest);
    float deviceDepth = image.sample(nearest, in.uv);
    float depth = clipPlanes.x < 0.0 ? deviceDepth : clipPlanes.x * deviceDepth /
        (clipPlanes.y * (1.0 - deviceDepth) + clipPlanes.x * deviceDepth);
    return float4(float3(depth), 1.0);
}
)msl";

}  // namespace XOS::Nerion::Detail

#endif
