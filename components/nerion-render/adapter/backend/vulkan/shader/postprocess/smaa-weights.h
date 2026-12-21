/**
 * @file smaa-weights.h
 * @brief SMAA 1x Medium edge-run search and area lookup for the vulkan backend.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SMAA_WEIGHTS_H
#define NXR_RENDER_ADAPTER_VULKAN_SMAA_WEIGHTS_H

namespace XOS::Nerion::Detail {

/**
 * @brief Record the four directional areas consumed by the neighborhood blend.
 */
inline constexpr auto vulkanSmaaWeights = R"glsl(#version 450
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;
layout(set=0,binding=0) uniform sampler2D edges;
layout(set=0,binding=1) uniform sampler2D atlas;
layout(push_constant) uniform Extent { vec2 pixelStep; };

vec2 SmaaEdgeAt(vec2 point, vec2 step) {
    vec2 uv = point * step;
    uv.y = 1.0 - uv.y;
    return textureLod(edges, uv, 0.0).rg;
}

float SmaaSearchLength(vec2 crossings, bool positive) {
    // The point-sampled search table shares the area texture below its first band.
    float u = crossings.x * 0.5 + (positive ? 0.5 : 0.0);
    vec2 pixel = clamp(floor(vec2(u, crossings.y) * vec2(66.0, 33.0)),
                         vec2(0.0), vec2(65.0, 32.0));
    ivec2 index = ivec2(pixel) + ivec2(0, 80);
    return round(texelFetch(atlas, index, 0).r * 255.0);
}

float SmaaSearch(vec2 point, vec2 step, bool horizontal, bool positive) {
    float direction = positive ? 1.0 : -1.0;
    vec2 advance = horizontal ? vec2(2.0 * direction, 0.0) : vec2(0.0, 2.0 * direction);
    vec2 crossings = vec2(0.0);
    // Sample on quarter-pixel offsets to gather the surrounding binary edges with one fetch.
    for (int i = 0; i < 8; ++i) {
        vec2 e = SmaaEdgeAt(point, step);
        crossings = horizontal ? e : e.gr;
        point += advance;
        if (crossings.y <= 0.8281 || crossings.x != 0.0) {
            break;
        }
    }
    // Undo the final stride, the quarter-pixel bias and the search table's one-pixel bias.
    float correction = SmaaSearchLength(crossings, horizontal ? positive : !positive) - 3.25;
    return (horizontal ? point.x : point.y) + direction * correction;
}

vec2 SmaaArea(vec2 distance, vec2 crossings) {
    vec2 pixel = 16.0 * floor(4.0 * crossings + 0.5) + sqrt(abs(distance));
    vec2 uv = (pixel + 0.5) / vec2(80.0, 113.0);
    return textureLod(atlas, uv, 0.0).rg;
}

vec4 SmaaWeights(vec2 uv, vec2 step) {
    // Snap to the pixel center before adding the reference's fractional search offsets.
    vec2 p = floor(uv / step) + 0.5;
    vec2 e = SmaaEdgeAt(p, step);
    vec4 weights = vec4(0.0);
    if (e.g > 0.0) {
        float left = SmaaSearch(p + vec2(-0.25, 0.125), step, true, false);
        float right = SmaaSearch(p + vec2(1.25, 0.125), step, true, true);
        float first = SmaaEdgeAt(vec2(left, p.y + 0.25), step).r;
        float last = SmaaEdgeAt(vec2(right + 1.0, p.y + 0.25), step).r;
        weights.rg = SmaaArea(vec2(left, right) - p.x, vec2(first, last));
    }
    if (e.r > 0.0) {
        float up = SmaaSearch(p + vec2(-0.125, 0.25), step, false, true);
        float down = SmaaSearch(p + vec2(-0.125, -1.25), step, false, false);
        float first = SmaaEdgeAt(vec2(p.x - 0.25, up), step).g;
        float last = SmaaEdgeAt(vec2(p.x - 0.25, down - 1.0), step).g;
        weights.ba = SmaaArea(vec2(up, down) - p.y, vec2(first, last));
    }
    return weights;
}

void main() {
    outputColor = SmaaWeights(vec2(texcoord.x, 1.0 - texcoord.y), pixelStep);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
