/**
 * @file ambient-occlusion.h
 * @brief Vulkan contact obscurance with a surface-aware filter and ambient-only resolve.
 */

#ifndef NXR_RENDER_ADAPTER_VULKAN_AMBIENT_OCCLUSION_SHADER_H
#define NXR_RENDER_ADAPTER_VULKAN_AMBIENT_OCCLUSION_SHADER_H

namespace XOS::Nerion::Detail {

/**
 * @brief Gather at reduced resolution and restore the signal against the full-size guides.
 */
inline constexpr auto vulkanAmbientOcclusion = R"glsl(#version 450
layout(set=0,binding=0) uniform sampler2D obscuranceImage;
layout(set=0,binding=1) uniform sampler2D depthImage;
layout(set=0,binding=2) uniform sampler2D normalImage;
layout(set=0,binding=3) uniform usampler2D responseImage;
layout(push_constant) uniform Occlusion {
    mat4 clipToWorld;
    vec4 trace;   // Near plane, far plane, world radius and bias.
    vec4 resolve; // Strength, pixel scale (negative for horizon), stride and orthographic flag.
};
layout(location=0) out vec4 outputColor;

// Vulkan image storage and fragment coordinates both start at the upper-left pixel.
vec4 AoRead(sampler2D image, ivec2 pixel) {
    return texelFetch(image, pixel, 0);
}

uvec4 AoReadResponse(ivec2 pixel) {
    return texelFetch(responseImage, pixel, 0);
}

ivec2 AoOutputPixel(ivec2 extent) {
    return ivec2(gl_FragCoord.xy);
}

)glsl";

}  // namespace XOS::Nerion::Detail
#endif
