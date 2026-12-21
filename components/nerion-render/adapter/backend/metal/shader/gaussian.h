/**
 * @file gaussian.h
 * @brief Metal raster and opacity stages for compact Gaussian instances.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_GAUSSIAN_H
#define NXR_RENDER_ADAPTER_METAL_GAUSSIAN_H

namespace XOS::Nerion::Detail {

/**
 * @brief Expand projected splats and shade the same three-sigma kernel as the GLSL backends.
 */
inline constexpr auto metalGaussian = R"metal(
struct GaussianInstance {
    float4 center;
    float4 axes;
    float4 rgba;
};

struct GaussianVarying {
    float4 position [[position]];
    float2 local;
    float4 tint [[flat]];
};

vertex GaussianVarying GaussianVertex(
    uint id [[vertex_id]], uint instance [[instance_id]],
    device const GaussianInstance* splats [[buffer(0)]],
    constant float4& controls [[buffer(1)]]) {
    const auto splat = splats[instance];
    float2 local = float2(id & 1, id >> 1) * 2.0 - 1.0;
    float4 clip = splat.center;
    clip.xy += clip.w * (splat.axes.xy * local.x + splat.axes.zw * local.y + controls.xy);
    return {clip, local, float4(splat.rgba.rgb, splat.rgba.a * controls.z)};
}

fragment float4 GaussianFragment(GaussianVarying in [[stage_in]],
                                 constant NxrSceneRaster& sceneRaster [[buffer(4)]]) {
    if (NxrSceneClipped(in.position, sceneRaster.clipping)) {
        discard_fragment();
    }
    float distanceSquared = dot(in.local, in.local);
    float alpha = min(0.99, in.tint.a * exp(-4.5 * distanceSquared));
    if (distanceSquared > 1.0 || alpha < 1.0 / 255.0) {
        discard_fragment();
    }
    return float4(in.tint.rgb * alpha, alpha);
}
)metal";

}  // namespace XOS::Nerion::Detail
#endif
