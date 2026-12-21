/**
 * @file depth-preview.h
 * @brief GLSL source for the Vulkan fullscreen program.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_DEPTH_PREVIEW_H
#define NXR_RENDER_ADAPTER_VULKAN_DEPTH_PREVIEW_H

namespace XOS::Nerion::Detail {

/**
 * @brief Convert the opaque pass's zero-to-one device depth to normalized linear distance.
 */
inline constexpr auto depthFragment = R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D sceneDepth;
layout(push_constant) uniform Parameters { vec2 clipPlanes; } parameters;
layout(location=0) in vec2 texcoord;
layout(location=0) out vec4 outputColor;

void main() {
    const float nearPlane = parameters.clipPlanes.x;
    const float farPlane = parameters.clipPlanes.y;
    const float deviceDepth = texture(sceneDepth, texcoord).r;
    const float depth = nearPlane < 0.0 ? deviceDepth : nearPlane * deviceDepth /
        (farPlane * (1.0 - deviceDepth) + nearPlane * deviceDepth);
    outputColor = vec4(vec3(depth), 1.0);
}
)glsl";

}  // namespace XOS::Nerion::Detail

#endif
