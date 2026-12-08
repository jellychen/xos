/**
 * @file glsl-gaussian.h
 * @brief Shared instanced Gaussian quad and coverage shaders for GLES and Vulkan.
 */

#ifndef NXR_ADAPTER_GLSL_GAUSSIAN_H
#define NXR_ADAPTER_GLSL_GAUSSIAN_H

namespace XOS::Nerion::Detail {

/**
 * @brief Expand a camera-projected Gaussian to its three-sigma quad.
 */
inline constexpr auto glslGaussianVertex = R"glsl(#version 300 es
layout(location=0) in vec4 center;
layout(location=1) in vec4 axes;
layout(location=2) in vec4 rgba;
#ifdef NXR_VULKAN
layout(push_constant) uniform GaussianControls { vec4 controls; };
layout(location=0) out vec2 kernel;
layout(location=1) flat out vec4 tint;
#define NXR_VERTEX_ID gl_VertexIndex
#else
precision highp float;
uniform vec4 controls;
out vec2 kernel;
flat out vec4 tint;
#define NXR_VERTEX_ID gl_VertexID
#endif
void main() {
    kernel = vec2(NXR_VERTEX_ID & 1, NXR_VERTEX_ID >> 1) * 2.0 - 1.0;
    vec4 clip = center;
    clip.xy += clip.w * (axes.xy * kernel.x + axes.zw * kernel.y + controls.xy);
#ifndef NXR_VULKAN
    clip.z = 2.0 * clip.z - clip.w;
#endif
    gl_Position = clip;
    tint = vec4(rgba.rgb, rgba.a * controls.z);
}
)glsl";

/**
 * @brief Evaluate elliptical Gaussian opacity before premultiplied over-compositing.
 */
inline constexpr auto glslGaussianFragment = R"glsl(#version 300 es
#ifdef NXR_VULKAN
layout(location=0) in vec2 kernel;
layout(location=1) flat in vec4 tint;
#else
precision highp float;
in vec2 kernel;
flat in vec4 tint;
#endif
layout(location=0) out vec4 outputColor;
void main() {
    if (NxrSceneClipped(gl_FragCoord, sceneRaster.clipping)) {
        discard;
    }
    float distanceSquared = dot(kernel, kernel);
    float alpha = min(0.99, tint.a * exp(-4.5 * distanceSquared));
    if (distanceSquared > 1.0 || alpha < 1.0 / 255.0) {
        discard;
    }
    outputColor = vec4(tint.rgb * alpha, alpha);
}
)glsl";

}  // namespace XOS::Nerion::Detail
#endif
