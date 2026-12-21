/**
 * @file gaussian-kernel.h
 * @brief Vulkan gaussian kernel.
 */

#ifndef NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_GAUSSIAN_KERNEL_H
#define NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_GAUSSIAN_KERNEL_H

namespace XOS::Nerion::Detail {

/**
 * @brief Expand a camera-projected Gaussian to its three-sigma quad.
 */
inline constexpr auto kVulkanGaussianVertex = R"glsl(layout(location=0) in vec4 center;
layout(location=1) in vec4 axes;
layout(location=2) in vec4 rgba;
layout(push_constant) uniform GaussianControls { vec4 controls; };
layout(location=0) out vec2 kernel;
layout(location=1) flat out vec4 tint;
#define NXR_RENDER_VERTEX_ID gl_VertexIndex
void main() {
    kernel = vec2(NXR_RENDER_VERTEX_ID & 1, NXR_RENDER_VERTEX_ID >> 1) * 2.0 - 1.0;
    vec4 clip = center;
    clip.xy += clip.w * (axes.xy * kernel.x + axes.zw * kernel.y + controls.xy);
    gl_Position = clip;
    tint = vec4(rgba.rgb, rgba.a * controls.z);
}
)glsl";

/**
 * @brief Evaluate elliptical Gaussian opacity before premultiplied over-compositing.
 */
inline constexpr auto kVulkanGaussianFragment = R"glsl(layout(location=0) in vec2 kernel;
layout(location=1) flat in vec4 tint;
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

#endif  // NXR_RENDER_ADAPTER_BACKEND_VULKAN_SHADER_GAUSSIAN_KERNEL_H
