/**
 * @file outline.h
 * @brief Native vulkan shader for Three.js OutlinePass. See postprocess/pass/three-license.txt.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_OUTLINE_SHADER_H
#define NXR_RENDER_ADAPTER_VULKAN_OUTLINE_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Convert depth masks, detect edges, filter their coverage and blend the result.
 */
inline constexpr auto vulkanOutline = R"glsl(#version 450
layout(set=0, binding=0) uniform sampler2D image0;
layout(set=0, binding=1) uniform sampler2D image1;
layout(set=0, binding=2) uniform sampler2D image2;
layout(set=0, binding=3) uniform sampler2D image3;
layout(set=0, binding=4) uniform sampler2D image4;
layout(push_constant) uniform OutlineControls { vec4 controls[3]; };
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;

void main() {
    vec4 info = controls[0];
    int stage = int(info.x);
    vec2 uv = texcoord;

    if (stage == 5) {
        float outside = 1.0 - textureLod(image0, uv, 0.0).a;
        float edge = 0.0;
        // Test the Sobel neighborhood at each radius so a wide outline still reaches
        // thin silhouettes. Solid interiors need no further mask reads.
        if (outside > 0.0) {
            for (float ring = 1.0; ring <= ceil(info.w); ring += 1.0) {
                vec2 step = min(ring, info.w) * info.yz;
                vec2 dx = vec2(step.x, 0.0);
                vec2 dy = vec2(0.0, step.y);
                float nw = textureLod(image0, uv - dx - dy, 0.0).a;
                float ne = textureLod(image0, uv + dx - dy, 0.0).a;
                float sw = textureLod(image0, uv - dx + dy, 0.0).a;
                float se = textureLod(image0, uv + dx + dy, 0.0).a;
                vec2 gradient = vec2(
                    ne + se - nw - sw + 2.0 * (textureLod(image0, uv + dx, 0.0).a - textureLod(image0, uv - dx, 0.0).a),
                    sw + se - nw - ne + 2.0 * (textureLod(image0, uv + dy, 0.0).a - textureLod(image0, uv - dy, 0.0).a));
                edge = max(edge, min(1.0, length(gradient) * 0.25));
                if (edge >= 1.0) {
                    break;
                }
            }
        }
        float alpha = edge * outside * controls[1].a;
        outputColor = vec4(controls[1].rgb * alpha, alpha);
        return;
    }
    if (stage == 0) {
        // Both native depths use the same centered projection and increasing distance.
        ivec2 size = textureSize(image0, 0);
        ivec2 cell = clamp(ivec2(uv * vec2(size)), ivec2(0), size - 1);
        float outside = texelFetch(image2, cell, 0).r;
        float selected = texelFetch(image0, cell, 0).r;
        float occluder = texelFetch(image1, cell, 0).r;
        float hidden = outside > 0.5 || selected > occluder ? 1.0 : 0.0;
        outputColor = vec4(outside, hidden, 1.0, 1.0);
        return;
    }

    if (stage == 1) {
        outputColor = texture(image0, uv);
        return;
    }

    if (stage == 2) {
        vec2 dx = vec2(info.y, 0.0);
        vec2 dy = vec2(0.0, info.z);
        vec2 right = texture(image0, uv + dx).rg;
        vec2 left = texture(image0, uv - dx).rg;
        vec2 above = texture(image0, uv + dy).rg;
        vec2 below = texture(image0, uv - dy).rg;
        float edge = length(vec2(right.r - left.r, above.r - below.r) * 0.5);
        // Classify the edge using the most visible of its four neighbors.
        float visibility = min(min(right.g, left.g), min(above.g, below.g));
        vec3 color = 1.0 - visibility > 0.001 ? controls[1].rgb : controls[2].rgb;
        outputColor = vec4(color, 1.0) * edge;
        return;
    }

    if (stage == 3) {
        // sigma = radius / 2. The normalized weights of the four pairs are constant.
        const float weights[4] = float[4](0.882496903, 0.606530660, 0.324652467, 0.135335283);
        vec4 sum = texture(image0, uv);
        vec2 offset = info.yz;
        for (int pair = 0; pair < 4; ++pair) {
            sum += (texture(image0, uv + offset) + texture(image0, uv - offset)) * weights[pair];
            offset += info.yz;
        }
        outputColor = sum / 4.89803063;
        return;
    }

    vec4 beauty = texture(image0, uv);
    vec2 mask = texture(image1, uv).rg;
    vec4 line = vec4(0.0);
    if (info.y > 0.0) {
        vec4 edge = texture(image2, uv);
        if (info.z > 0.0) {
            edge += texture(image3, uv) * info.z;
        }
        line = info.y * mask.r * edge;
    }
    if (info.w > 0.0) {
        float visibility = mask.g < 1.0 ? 1.0 : 0.5;
        line += visibility * (1.0 - mask.r) * (1.0 - texture(image4, uv * 6.0).r);
    }
    // Match the reference's additive blend factors and preserve valid View coverage in HDR.
    outputColor = vec4(beauty.rgb + line.rgb * line.a, min(beauty.a + line.a, 1.0));
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
