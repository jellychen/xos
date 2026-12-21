/**
 * @file bokeh.h
 * @brief Native depth-of-field shader for the GLES backend.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_BOKEH_SHADER_H
#define NXR_RENDER_ADAPTER_GLES_BOKEH_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Sample the retained scene depth and resolve the 41-tap reference bokeh kernel.
 */
inline constexpr auto glesBokehFragment = R"glsl(#version 300 es
precision highp float;
in vec2 texcoord;
uniform highp sampler2D image;
uniform highp sampler2D depthImage;
uniform vec4 lens;
uniform vec4 projection;
out vec4 outputColor;

void main() {
    vec2 uv = texcoord;
    float rawDepth = texture(depthImage, uv).r;
    // Use positive camera distance to keep focus in world-space units for both projections.
    float distance = projection.z != 0.0 ? mix(projection.x, projection.y, rawDepth)
        : projection.x * (projection.y / mix(projection.y, projection.x, rawDepth));
    float blur = clamp((lens.x - distance) * lens.y, -lens.z, lens.z);
    vec4 sum = texture(image, uv);
    // The projected radius is measured in pixel widths. Skip the full kernel at exact focus.
    if (abs(blur) * projection.w <= 0.0001) {
        outputColor = sum;
        return;
    }
    vec2 radius = blur * vec2(1.0, lens.w);
    // Opposite taps cancel directional bias. The reference uses one outer ring and three
    // alternating inner rings. Accumulate premultiplied RGBA to preserve transparent edges.
    const vec2 axis[4] = vec2[4](
        vec2(0.0, 0.4), vec2(0.4, 0.0), vec2(0.29, 0.29), vec2(-0.29, 0.29)
    );
    const vec2 oblique[4] = vec2[4](
        vec2(0.15, 0.37), vec2(-0.15, 0.37), vec2(0.37, 0.15), vec2(-0.37, 0.15)
    );
    for (int i = 0; i < 4; ++i) {
        vec2 a = axis[i] * radius;
        vec2 b = oblique[i] * radius;
        sum += texture(image, uv + a) + texture(image, uv - a);
        sum += texture(image, uv + b) + texture(image, uv - b);
        sum += texture(image, uv + b * 0.9) + texture(image, uv - b * 0.9);
        sum += texture(image, uv + a * 0.7) + texture(image, uv - a * 0.7);
        sum += texture(image, uv + a * 0.4) + texture(image, uv - a * 0.4);
    }
    outputColor = sum * (1.0 / 41.0);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
