/**
 * @file depth-mirror.h
 * @brief Vulkan shaders for a projected mirror with blended depth-based coverage.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_SHADER_DEPTH_MIRROR_H
#define NXR_RENDER_ADAPTER_VULKAN_SHADER_DEPTH_MIRROR_H

namespace XOS::Nerion::Detail {

/**
 * @brief Keep the position's homogeneous XY for projecting onto the centered capture.
 */
inline constexpr auto depthMirrorVertex = R"glsl(#version 450
layout(location=0) in vec3 position;
layout(location=0) out vec3 screen;
layout(push_constant) uniform Mirror {
    mat4 transform;
    vec4 tint;
    vec4 height;
    vec4 divisor;
    vec4 controls;
} mirror;
void main() {
    gl_Position = mirror.transform * vec4(position, 1.0);
    screen = gl_Position.xyw;
}
)glsl";

/**
 * @brief Sample nearest depth and blend the filtered linear reflection over the view.
 */
inline constexpr auto depthMirrorFragment = R"glsl(#version 450
layout(location=0) in vec3 screen;
layout(location=0) out vec4 outputColor;
layout(set=0,binding=0) uniform sampler2D reflectedColor;
layout(set=0,binding=1) uniform sampler2D reflectedDepth;
layout(push_constant) uniform Mirror {
    mat4 transform;
    vec4 tint;
    vec4 height;
    vec4 divisor;
    vec4 controls;
} mirror;
void main() {
    if (NxrCameraClipped(gl_FragCoord, sceneRaster.clipping, rasterMaterial.clipping)) {
        discard;
    }
    // The reflected camera reverses X, while native image rows increase downward.
    vec2 ndc = vec2(-1.0, 1.0) * (screen.xy / screen.z - mirror.controls.zw);
    vec2 uv = vec2(ndc.x, -ndc.y) * 0.5 + 0.5;
    float depth = texture(reflectedDepth, uv).r;
    vec4 clip = vec4(ndc, depth, 1.0);
    if (depth >= 1.0) {
        // Recover the original far depth to shade the reflected background.
        if (mirror.controls.y <= 0.0 || abs(mirror.divisor.z) < 1e-8) discard;
        clip.z = (mirror.controls.y - dot(mirror.divisor.xyw, clip.xyw)) / mirror.divisor.z;
    }
    float divisor = dot(mirror.divisor, clip);
    if (divisor <= 0.0) discard;
    float height = max(0.0, dot(mirror.height, clip) / divisor);
    float range = abs(mirror.controls.x);
    if (height > range) discard;
    float fade = mirror.controls.x > 0.0 ? 1.0 - height / range : 1.0;
    float alpha = mirror.tint.a * fade * fade;
    vec3 base = texture(reflectedColor, uv).rgb;
    vec3 rgb = mix(2.0 * base * mirror.tint.rgb,
        1.0 - 2.0 * (1.0 - base) * (1.0 - mirror.tint.rgb), step(vec3(0.5), base));
    outputColor = vec4(rgb * alpha, alpha);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
