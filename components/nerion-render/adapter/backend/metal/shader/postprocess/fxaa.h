/**
 * @file fxaa.h
 * @brief FXAA fragment shader for a linear-filtered Metal image.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_FXAA_H
#define NXR_RENDER_ADAPTER_METAL_FXAA_H

namespace XOS::Nerion::Detail {

/**
 * @brief Use the reference edge search in the bottom-up logical UV direction.
 */
inline constexpr auto metalFxaaFragment = R"msl(
constexpr sampler fxaaSampler(address::clamp_to_edge, filter::linear);

float Luma(texture2d<float> image, float2 uv) {
    return dot(image.sample(fxaaSampler, uv).rgb, float3(0.3, 0.59, 0.11));
}

fragment float4 FxaaFragment(Varying in [[stage_in]],
    texture2d<float> image [[texture(0)]], constant float2& pixelSize [[buffer(0)]]) {
    float2 uv = in.uv;
    float2 dx = float2(pixelSize.x, 0.0);
    float2 dy = float2(0.0, -pixelSize.y);
    float4 center = image.sample(fxaaSampler, uv);
    float m = dot(center.rgb, float3(0.3, 0.59, 0.11));
    float n = Luma(image, uv + dy);
    float s = Luma(image, uv - dy);
    float e = Luma(image, uv + dx);
    float w = Luma(image, uv - dx);
    float high = max(max(max(max(n, e), s), w), m);
    float low = min(min(min(min(n, e), s), w), m);
    float contrast = high - low;
    if (contrast < max(0.0312, 0.063 * high)) {
        return center;
    }

    float ne = Luma(image, uv + dx + dy);
    float nw = Luma(image, uv - dx + dy);
    float se = Luma(image, uv + dx - dy);
    float sw = Luma(image, uv - dx - dy);
    float average = (2.0 * (n + e + s + w) + ne + nw + se + sw) * (1.0 / 12.0);
    float subpixel = smoothstep(0.0, 1.0, clamp(abs(average - m) / contrast, 0.0, 1.0));

    // Choose the edge tangent and follow the stronger cross-edge gradient.
    float horizontal = 2.0 * abs(n + s - 2.0 * m) + abs(ne + se - 2.0 * e) + abs(nw + sw - 2.0 * w);
    float vertical = 2.0 * abs(e + w - 2.0 * m) + abs(ne + nw - 2.0 * n) + abs(se + sw - 2.0 * s);
    bool alongX = horizontal >= vertical;
    float2 tangent = alongX ? dx : dy;
    float2 across = alongX ? dy : dx;
    float positive = alongX ? n : e;
    float negative = alongX ? s : w;
    if (abs(positive - m) < abs(negative - m)) {
        across = -across;
        positive = negative;
    }
    float2 edge = uv + across * 0.5;
    float edgeLuma = (m + positive) * 0.5;
    float stopAt = abs(positive - m) * 0.25;
    const float steps[6] = {1.0, 1.5, 2.0, 2.0, 2.0, 4.0};

    // Find the first dissimilar sample in each direction and retain its luminance sign.
    float2 positiveUV = edge + tangent * steps[0];
    float2 negativeUV = edge - tangent * steps[0];
    float positiveDelta = Luma(image, positiveUV) - edgeLuma;
    float negativeDelta = Luma(image, negativeUV) - edgeLuma;
    for (int index = 1; index < 6 && abs(positiveDelta) < stopAt; ++index) {
        positiveUV += tangent * steps[index];
        positiveDelta = Luma(image, positiveUV) - edgeLuma;
    }
    for (int index = 1; index < 6 && abs(negativeDelta) < stopAt; ++index) {
        negativeUV -= tangent * steps[index];
        negativeDelta = Luma(image, negativeUV) - edgeLuma;
    }
    if (abs(positiveDelta) < stopAt) positiveUV += tangent * 8.0;
    if (abs(negativeDelta) < stopAt) negativeUV -= tangent * 8.0;
    float pDistance = alongX ? positiveUV.x - uv.x : uv.y - positiveUV.y;
    float nDistance = alongX ? uv.x - negativeUV.x : negativeUV.y - uv.y;
    float nearest = min(pDistance, nDistance);
    float delta = pDistance <= nDistance ? positiveDelta : negativeDelta;
    float edgeBlend = (delta >= 0.0) == (m >= edgeLuma) ? 0.0 : 0.5 - nearest / (pDistance + nDistance);
    return image.sample(fxaaSampler, uv + across * max(subpixel * subpixel, edgeBlend));
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
