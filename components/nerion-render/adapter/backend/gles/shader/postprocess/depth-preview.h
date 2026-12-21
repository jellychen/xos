/**
 * @file depth-preview.h
 * @brief GLES visualization of sampleable scene depth.
 */

#ifndef NXR_RENDER_ADAPTER_GLES_DEPTH_PREVIEW_H
#define NXR_RENDER_ADAPTER_GLES_DEPTH_PREVIEW_H

namespace XOS::Nerion::Detail {

/**
 * @brief Normalize opaque scene depth for inspecting the depth surface.
 */
inline constexpr auto glesDepthPreview = R"glsl(#version 300 es
precision highp float;
in vec2 texcoord;
uniform highp sampler2D depthImage;
uniform vec2 clipPlanes;
out vec4 outputColor;
void main() {
    float deviceDepth = texture(depthImage, texcoord).r;
    // Cancel the far-plane factor to express (distance - near) / (far - near).
    float depth = clipPlanes.x < 0.0 ? deviceDepth : clipPlanes.x * deviceDepth /
        (clipPlanes.y * (1.0 - deviceDepth) + clipPlanes.x * deviceDepth);
    outputColor = vec4(vec3(depth), 1.0);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
