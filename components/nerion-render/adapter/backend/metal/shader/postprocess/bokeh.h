/**
 * @file bokeh.h
 * @brief Native depth-of-field shader for the Metal backend.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_BOKEH_SHADER_H
#define NXR_RENDER_ADAPTER_METAL_BOKEH_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Sample the retained scene depth and resolve the 41-tap reference bokeh kernel.
 */
inline constexpr auto metalBokehFragment = R"msl(
fragment float4 BokehFragment(Varying in [[stage_in]], constant float4* controls [[buffer(0)]],
                              texture2d<float> image [[texture(0)]],
                              depth2d<float> depthImage [[texture(1)]]) {
    constexpr sampler nearest(address::clamp_to_edge, filter::nearest);
    constexpr sampler linear(address::clamp_to_edge, filter::linear);
    const float4 lens = controls[0];
    const float4 projection = controls[1];
    const float2 uv = in.uv;
    const float rawDepth = depthImage.sample(nearest, uv);
    // Use positive camera distance to keep focus in world-space units for both projections.
    float distance = projection.z != 0.0 ? mix(projection.x, projection.y, rawDepth)
        : projection.x * (projection.y / mix(projection.y, projection.x, rawDepth));
    float blur = clamp((lens.x - distance) * lens.y, -lens.z, lens.z);
    float4 sum = image.sample(linear, uv);
    // The projected radius is measured in pixel widths. Skip the full kernel at exact focus.
    if (abs(blur) * projection.w <= 0.0001) {
        return sum;
    }
    float2 radius = blur * float2(1.0, -lens.w);
    // Opposite taps cancel directional bias. The reference uses one outer ring and three
    // alternating inner rings. Accumulate premultiplied RGBA to preserve transparent edges.
    const float2 axis[4] = {
        float2(0.0, 0.4), float2(0.4, 0.0), float2(0.29, 0.29), float2(-0.29, 0.29)
    };
    const float2 oblique[4] = {
        float2(0.15, 0.37), float2(-0.15, 0.37), float2(0.37, 0.15), float2(-0.37, 0.15)
    };
    for (int i = 0; i < 4; ++i) {
        float2 a = axis[i] * radius;
        float2 b = oblique[i] * radius;
        sum += image.sample(linear, uv + a) + image.sample(linear, uv - a);
        sum += image.sample(linear, uv + b) + image.sample(linear, uv - b);
        sum += image.sample(linear, uv + b * 0.9) + image.sample(linear, uv - b * 0.9);
        sum += image.sample(linear, uv + a * 0.7) + image.sample(linear, uv - a * 0.7);
        sum += image.sample(linear, uv + a * 0.4) + image.sample(linear, uv - a * 0.4);
    }
    return sum * (1.0 / 41.0);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
