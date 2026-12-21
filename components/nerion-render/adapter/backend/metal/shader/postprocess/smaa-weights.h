/**
 * @file smaa-weights.h
 * @brief SMAA 1x Medium edge-run search and area lookup for the metal backend.
 */

#ifndef NXR_RENDER_ADAPTER_METAL_SMAA_WEIGHTS_H
#define NXR_RENDER_ADAPTER_METAL_SMAA_WEIGHTS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Record the four directional areas consumed by the neighborhood blend.
 */
inline constexpr auto metalSmaaWeights = R"msl(
constexpr sampler smaaLinear(address::clamp_to_edge, filter::linear);

float2 SmaaEdgeAt(texture2d<float> edges, float2 point, float2 step) {
    float2 uv = point * step;
    uv.y = 1.0 - uv.y;
    return edges.sample(smaaLinear, uv).rg;
}

float SmaaSearchLength(texture2d<float> atlas, float2 crossings, bool positive) {
    // The point-sampled search table shares the area texture below its first band.
    float u = crossings.x * 0.5 + (positive ? 0.5 : 0.0);
    float2 pixel = clamp(floor(float2(u, crossings.y) * float2(66.0, 33.0)),
                         float2(0.0), float2(65.0, 32.0));
    uint2 index = uint2(pixel) + uint2(0, 80);
    return round(atlas.read(index).r * 255.0);
}

float SmaaSearch(texture2d<float> edges, texture2d<float> atlas, float2 point, float2 step, bool horizontal, bool positive) {
    float direction = positive ? 1.0 : -1.0;
    float2 advance = horizontal ? float2(2.0 * direction, 0.0) : float2(0.0, 2.0 * direction);
    float2 crossings = float2(0.0);
    // Sample on quarter-pixel offsets to gather the surrounding binary edges with one fetch.
    for (int i = 0; i < 8; ++i) {
        float2 e = SmaaEdgeAt(edges, point, step);
        crossings = horizontal ? e : e.gr;
        point += advance;
        if (crossings.y <= 0.8281 || crossings.x != 0.0) {
            break;
        }
    }
    // Undo the final stride, the quarter-pixel bias and the search table's one-pixel bias.
    float correction = SmaaSearchLength(atlas, crossings, horizontal ? positive : !positive) - 3.25;
    return (horizontal ? point.x : point.y) + direction * correction;
}

float2 SmaaArea(texture2d<float> atlas, float2 distance, float2 crossings) {
    float2 pixel = 16.0 * floor(4.0 * crossings + 0.5) + sqrt(abs(distance));
    float2 uv = (pixel + 0.5) / float2(80.0, 113.0);
    return atlas.sample(smaaLinear, uv).rg;
}

float4 SmaaWeights(texture2d<float> edges, texture2d<float> atlas, float2 uv, float2 step) {
    // Snap to the pixel center before adding the reference's fractional search offsets.
    float2 p = floor(uv / step) + 0.5;
    float2 e = SmaaEdgeAt(edges, p, step);
    float4 weights = float4(0.0);
    if (e.g > 0.0) {
        float left = SmaaSearch(edges, atlas, p + float2(-0.25, 0.125), step, true, false);
        float right = SmaaSearch(edges, atlas, p + float2(1.25, 0.125), step, true, true);
        float first = SmaaEdgeAt(edges, float2(left, p.y + 0.25), step).r;
        float last = SmaaEdgeAt(edges, float2(right + 1.0, p.y + 0.25), step).r;
        weights.rg = SmaaArea(atlas, float2(left, right) - p.x, float2(first, last));
    }
    if (e.r > 0.0) {
        float up = SmaaSearch(edges, atlas, p + float2(-0.125, 0.25), step, false, true);
        float down = SmaaSearch(edges, atlas, p + float2(-0.125, -1.25), step, false, false);
        float first = SmaaEdgeAt(edges, float2(p.x - 0.25, up), step).g;
        float last = SmaaEdgeAt(edges, float2(p.x - 0.25, down - 1.0), step).g;
        weights.ba = SmaaArea(atlas, float2(up, down) - p.y, float2(first, last));
    }
    return weights;
}

fragment float4 SmaaWeightsFragment(
    Varying in [[stage_in]], constant float2& step [[buffer(0)]],
    texture2d<float> edges [[texture(0)]], texture2d<float> atlas [[texture(1)]]) {
    return SmaaWeights(edges, atlas, float2(in.uv.x, 1.0 - in.uv.y), step);
}
)msl";

}  // namespace XOS::Nerion::Detail
#endif
