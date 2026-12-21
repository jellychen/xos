/**
 * @file render-pixelated.h
 * @brief Low-resolution depth and normal edge resolve for the vulkan backend.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_RENDER_PIXELATED_SHADER_H
#define NXR_RENDER_ADAPTER_VULKAN_RENDER_PIXELATED_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Apply the Three.js r187 RenderPixelatedPass edge response. See three-license.txt.
 */
inline constexpr auto vulkanRenderPixelated = R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D beauty;
layout(set=0,binding=1) uniform sampler2D depths;
layout(set=0,binding=2) uniform sampler2D normals;
layout(push_constant) uniform PixelatedControls { vec4 controls; };
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;

vec4 ResolvePixelated(vec2 uv) {
    ivec2 limit = textureSize(beauty, 0) - 1;
    ivec2 center = clamp(ivec2(uv * vec2(limit + 1)), ivec2(0), limit);
    vec4 color = texelFetch(beauty, center, 0);
    if (controls.x == 0.0 && controls.y == 0.0) {
        return color;
    }

    // Work on adjacent low-resolution texels. Depth uses the device projection's [0, 1] range.
    float depth = texelFetch(depths, center, 0).r;
    vec3 surface = controls.x > 0.0 ? texelFetch(normals, center, 0).rgb * 2.0 - 1.0 : vec3(0.0);
    const ivec2 offsets[4] = ivec2[4](ivec2(1, 0), ivec2(-1, 0), ivec2(0, 1), ivec2(0, -1));
    float depthDrop = 0.0;
    float normalChange = 0.0;
    for (int edge = 0; edge < 4; ++edge) {
        ivec2 neighbor = clamp(center + offsets[edge], ivec2(0), limit);
        float difference = texelFetch(depths, neighbor, 0).r - depth;
        depthDrop += max(difference, 0.0);
        if (controls.x > 0.0) {
            vec3 next = texelFetch(normals, neighbor, 0).rgb * 2.0 - 1.0;
            // Give the crease to the shallower surface whose normal points more toward the bias.
            float facing = smoothstep(-0.01, 0.01, dot(surface - next, vec3(1.0)));
            float visible = difference > -0.01 ? 1.0 : 0.0;
            normalChange += (1.0 - dot(surface, next)) * visible * facing;
        }
    }
    // The reference quantizes falling depth into half- and full-strength dark edges.
    float depthEdge = floor(smoothstep(0.01, 0.02, depthDrop) * 2.0) * 0.5;
    float strength = controls.y > 0.0 && depthEdge > 0.0
        ? 1.0 - controls.y * depthEdge : 1.0 + controls.x * step(0.1, normalChange);

    // The View compositor expects valid premultiplied coverage even where RGB is brightened.
    return vec4(color.rgb * strength, min(color.a * strength, 1.0));
}

void main() {
    outputColor = ResolvePixelated(texcoord);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
